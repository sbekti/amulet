#!/usr/bin/env python3
"""The charm's glow (components/muse/muse_glow.c): the same pixels however LVGL cuts the screen up and in either byte
order, nothing outside its boxes, what stays in front, and no memory."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"

HARNESS = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "muse_glow.h"

#define N 480
static int no_memory, blocks;
void *heap_caps_malloc(size_t size, unsigned caps) { (void)caps; if (no_memory) return NULL; blocks++; return malloc(size); }

static uint16_t whole[N * N], parts[N * N], black[N * N];

static bool boxed(int x, int y)
{
    for (int i = 0; i < MUSE_GLOW_BOXES; i++) {
        int x0, y0, x1, y1;
        muse_glow_box(i, &x0, &y0, &x1, &y1);
        assert(!(x0 & 1) && !(y0 & 1) && !(x1 & 1) && !(y1 & 1));   /* the panel's windows are even */
        if (x >= x0 && x < x1 && y >= y0 && y < y1) return true;
    }
    return false;
}

int main(void)
{
    no_memory = 1;
    assert(!muse_glow_start() && !muse_glow_on());
    muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N, false);
    assert(!memcmp(whole, black, sizeof(whole)));
    no_memory = 0;
    assert(muse_glow_start() && muse_glow_start() && muse_glow_on() && blocks == 1);

    for (uint32_t ms = 0, step = 0; ms < 20000; ms += 16 + step * 97, step++) {
        muse_glow_step(ms, step % 3 ? 255 : 0, false);
        memset(whole, 0, sizeof(whole));
        muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N, false);
        for (int i = 0; i < N * N; i++) assert(!whole[i] || boxed(i % N, i / N));
        memset(parts, 0, sizeof(parts));
        int w = 34 + step % 5 * 38, h = 6 + step % 7 * 18;
        for (int y = 0; y < N; y += h) {
            for (int x = 0; x < N; x += w) {
                int cols = x + w > N ? N - x : w, rows = y + h > N ? N - y : h;
                muse_glow_paint((uint8_t *)&parts[y * N + x], N * 2, x, y, cols, rows, true);
            }
        }
        for (int i = 0; i < N * N; i++) assert(whole[i] == __builtin_bswap16(parts[i]));
    }
    assert(whole[N / 2] && whole[N * (N / 2)] && whole[N * (N / 2) + N - 1] && whole[N * (N - 1) + N / 2] && !whole[0]);

    /* White stays white behind it, and shows it when the light goes over. */
    memset(whole, 0xFF, sizeof(whole));
    muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N, false);
    for (int i = 0; i < N * N; i++) assert(whole[i] == 0xFFFF);
    muse_glow_step(20016, 255, true);
    muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N, false);
    int changed = 0;
    for (int i = 0; i < N; i++) changed += whole[i] != 0xFFFF;
    assert(changed > N / 2);

    muse_glow_stop();
    assert(!muse_glow_on());
    return 0;
}
"""


class Glow(unittest.TestCase):
    def test_pixels(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "sdkconfig.h").write_text("#define CONFIG_SPIRAM 1\n")
            source = Path(tmp) / "glow.c"
            source.write_text(HARNESS)
            exe = Path(tmp) / "glow"
            subprocess.run(["cc", "-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(), "-I", tmp,
                            "-I", str(ROOT / "simulator/compat"), "-I", str(MUSE), str(source), str(MUSE / "muse_glow.c"),
                            "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
