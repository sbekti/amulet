#!/usr/bin/env python3
"""The charm's glow (components/muse/muse_glow.c): the same pixels however LVGL cuts the screen up and when it goes to the
panel without LVGL, what stays in front, what happens without memory, and the wave that real speech makes in it."""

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
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "muse_glow.h"
#include "speech_levels.h"

#define N 480
static int blocks_left = 1000, blocks;
void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    if (!blocks_left) return NULL;
    blocks_left--, blocks++;
    return memset(malloc(size), 0xA5, size);
}

static uint16_t under[N * N], panel[N * N], whole[N * N];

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

/* What LVGL's path shows of `under`. */
static void paint_whole(void)
{
    memcpy(whole, under, sizeof(whole));
    muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N);
}

/* LVGL draws a part of `under`: kept, lit, and on the panel. */
static void redraw(int x0, int y0, int x1, int y1, int w, int h)
{
    static uint16_t piece[N * N];
    for (int y = y0; y < y1; y += h) {
        for (int x = x0; x < x1; x += w) {
            int cols = x + w > x1 ? x1 - x : w, rows = y + h > y1 ? y1 - y : h;
            for (int r = 0; r < rows; r++) memcpy(&piece[r * cols], &under[(y + r) * N + x], cols * 2);
            muse_glow_keep((uint8_t *)piece, cols * 2, x, y, cols, rows);
            muse_glow_paint((uint8_t *)piece, cols * 2, x, y, cols, rows);
            for (int r = 0; r < rows; r++) memcpy(&panel[(y + r) * N + x], &piece[r * cols], cols * 2);
        }
    }
}

/* As boards/muse_lcd_bands.c's parts. How many pixels. */
static int send(void)
{
    static uint16_t part[MUSE_GLOW_PART_BYTES / 2 + 8];
    int sent = 0;
    for (int i = 0; i < MUSE_GLOW_PARTS; i++) {
        memset(part, 0x5A, sizeof(part));
        muse_board_win_t w = muse_glow_render((uint8_t *)part, i);
        assert(!((w.x | w.y | w.w | w.h) & 1) && w.w > 0 && w.h > 0 && w.x >= 0 && w.y >= 0 && w.x + w.w <= N && w.y + w.h <= N);
        assert(w.w * w.h * 2 <= MUSE_GLOW_PART_BYTES && part[MUSE_GLOW_PART_BYTES / 2] == 0x5A5A);
        for (int r = 0; r < w.h; r++) memcpy(&panel[(w.y + r) * N + w.x], &part[r * w.w], w.w * 2);
        sent += w.w * w.h;
    }
    return sent;
}

static void blob(int x0, int y0, int w, int h, uint16_t color)
{
    for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) under[y * N + x] = color ? color + x * y : 0;
}

static void check_pixels(void)
{
    blocks_left = 0;
    assert(!muse_glow_start(0, 0) && !muse_glow_on() && !muse_glow_kept());
    muse_glow_paint((uint8_t *)whole, N * 2, 0, 0, N, N);
    muse_glow_keep((uint8_t *)whole, N * 2, 0, 0, N, N);
    muse_glow_forget();
    blocks_left = 1000;
    assert(muse_glow_start(0, 0) && muse_glow_start(0, 0) && blocks == 1);

    blob(15, 240, 104, 104, 0x8210);   /* a button, the time, icons */
    blob(33, 24, 130, 50, 0xFFFF);
    blob(309, 17, 140, 33, 0x1234);
    muse_glow_step(0, 0, false);
    muse_glow_forget();
    redraw(0, 0, N, N, 94, 38);
    assert(muse_glow_kept());
    for (uint32_t ms = 16, k = 0; ms < 20000; ms += 16 + k * 37, k++) {
        muse_glow_step(ms, k % 3 ? 255 : 0, k % 7 == 6);
        int sent = send();
        assert(sent == 74000);
        paint_whole();
        assert(!memcmp(whole, panel, sizeof(whole)));
        for (int i = 0; i < N * N; i++) assert(whole[i] == under[i] || boxed(i % N, i / N));
        if (k % 4 == 1) {   /* the time changes, an icon goes */
            blob(33 + k % 60, 24, 60, 50, k % 8 == 1 ? 0 : 0x4321 + k);
            redraw(30, 20, 230, 80, 70, 26);
            assert(muse_glow_kept());
        }
    }
    /* The same all around on another's picture, such as a slide's. */
    memset(panel, 0, sizeof(panel));
    muse_glow_paint_plain((uint8_t *)panel, N * 2, 0, 0, N, N);
    assert(!muse_glow_kept());
    assert(panel[N / 2] && panel[N * (N / 2)] && panel[N * (N / 2) + N - 1] && panel[N * (N - 1) + N / 2] && !panel[N * (N / 2) + N / 2]);

    /* Bright pixels stay as they are in front of it, and show it when it goes over them. More of them than it keeps: LVGL
     * has to draw, until there are fewer. */
    memset(under, 0xFF, sizeof(under));
    muse_glow_step(20016, 255, false);
    muse_glow_forget();
    redraw(0, 0, N, N, N, 120);
    assert(!muse_glow_kept() && !memcmp(panel, under, sizeof(panel)));
    muse_glow_step(20032, 255, true);
    paint_whole();
    int changed = 0;
    for (int i = 0; i < N; i++) changed += whole[i] != 0xFFFF;
    assert(changed > N / 2);
    memset(under, 0, sizeof(under));
    muse_glow_forget();
    redraw(0, 0, N, N, N, 120);
    assert(muse_glow_kept());

    muse_glow_still(false);
    paint_whole();
    memcpy(panel, whole, sizeof(panel));
    muse_glow_still(false);
    paint_whole();
    assert(!memcmp(panel, whole, sizeof(panel)));
    muse_glow_stop();
    muse_glow_stop();
    assert(!muse_glow_on());
}

/* How much light there is along the edge, from pixel `from` to `to` clockwise from the top's left end. */
static double light_of(int from, int to)
{
    double sum = 0;
    for (int i = from; i < to; i++) {
        for (int d = 0; d < 40; d++) {
            int x = i < N ? i : i < 2 * N ? N - 1 - d : i < 3 * N ? 3 * N - 1 - i : d;
            int y = i < N ? d : i < 2 * N ? i - N : i < 3 * N ? N - 1 - d : 4 * N - 1 - i;
            uint16_t c = __builtin_bswap16(whole[y * N + x]);
            sum += (c >> 11) + (c >> 6 & 31) + (c & 31);
        }
    }
    return sum;
}

#define STEPS 1500   /* 24 s */
static double voice[STEPS], near[STEPS], away[STEPS], all[STEPS];

/* How alike a and b are, b `lag` steps later. */
static double alike(const double *a, const double *b, int lag)
{
    double ma = 0, mb = 0, ab = 0, aa = 0, bb = 0;
    int n = STEPS - lag;
    for (int i = 0; i < n; i++) ma += a[i] / n, mb += b[i + lag] / n;
    for (int i = 0; i < n; i++) {
        double p = a[i] - ma, q = b[i + lag] - mb;
        ab += p * q, aa += p * p, bb += q * q;
    }
    return ab / sqrt(aa * bb);
}

static int best(const double *b, double *how)
{
    int at = 0;
    for (int lag = 0; lag < 60; lag++) if (alike(voice, b, lag) > alike(voice, b, at)) at = lag;
    *how = alike(voice, b, at);
    return at * 16;
}

/* The recording, over and over: the light rises and falls with it, first at the Talk button and later at the far corner. */
static void check_speech(void)
{
    memset(under, 0, sizeof(under));
    assert(muse_glow_start(0, 0));
    double loud = 0, quiet = 0;
    int louds = 0, quiets = 0;
    for (int i = 0; i < STEPS; i++) {
        int level = SPEECH[i * 16 / 20 % sizeof(SPEECH)];
        muse_glow_step(i * 16, level, false);
        paint_whole();
        voice[i] = level;
        near[i] = light_of(330, 410);                     /* beside the Talk button */
        away[i] = light_of(3 * N - 110, 3 * N - 72) + light_of(3 * N + 72, 3 * N + 110);   /* the far corner's two ends */
        all[i] = light_of(72, N - 72) + light_of(N + 72, 2 * N - 72) + light_of(2 * N + 72, 3 * N - 72) + light_of(3 * N + 72, 4 * N - 72);
        if (i > 100 && level > 200) loud += near[i], louds++;
        if (i > 100 && !level && !SPEECH[(i * 16 / 20 + sizeof(SPEECH) - 8) % sizeof(SPEECH)]) quiet += near[i], quiets++;
    }
    muse_glow_stop();
    double how_near, how_away;
    int first = best(near, &how_near), later = best(away, &how_away);
    printf("near %d ms (%.2f), far %d ms (%.2f), loud/quiet %.2f\n", first, how_near, later, how_away, loud / louds / (quiet / quiets));
    assert(how_near > 0.5 && how_away > 0.5);
    assert(first <= 150 && later - first >= 300 && later - first <= 600);
    assert(loud / louds > 1.6 * quiet / quiets);
}

int main(void)
{
    check_pixels();
    check_speech();
    return 0;
}
"""


class Glow(unittest.TestCase):
    def test_glow(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "sdkconfig.h").write_text("#define CONFIG_SPIRAM 1\n")
            source = Path(tmp) / "glow.c"
            source.write_text(HARNESS)
            exe = Path(tmp) / "glow"
            subprocess.run(["cc", "-O2", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(), "-I", tmp,
                            "-I", str(ROOT / "simulator/compat"), "-I", str(MUSE), "-I", str(ROOT / "tests"), str(source),
                            str(MUSE / "muse_glow.c"), "-lm", "-o", str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")


if __name__ == "__main__":
    unittest.main()
