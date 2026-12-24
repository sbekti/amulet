#!/usr/bin/env python3
"""muse_rgb565_swap.h swaps the bytes of the pixels it is given, wherever they start, and no others."""
import os
import shlex
import subprocess
import tempfile
import unittest
from pathlib import Path

from host_sanitizers import sanitizer_flags

MUSE = Path(__file__).resolve().parent.parent / "components/muse"
PROGRAM = """
#include "muse_rgb565_swap.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
int main(void) {
    static uint16_t px[200], was[200];
    for (int turn = 0; turn < 20000; turn++) {
        int from = rand() % 9, n = rand() % 180;
        for (int i = 0; i < 200; i++) px[i] = was[i] = (uint16_t)rand();
        muse_rgb565_swap(px + from, (unsigned)n);
        for (int i = 0; i < 200; i++) {
            assert(px[i] == (i >= from && i < from + n ? (uint16_t)(was[i] << 8 | was[i] >> 8) : was[i]));
        }
    }
    return 0;
}
"""


class SwapTest(unittest.TestCase):
    def test_swap(self):
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "swap.c").write_text(PROGRAM)
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"),
                            "-Wall", "-Wextra", "-Werror", f"-I{MUSE}", f"{tmp}/swap.c", "-o", f"{tmp}/swap"], check=True)
            subprocess.run([f"{tmp}/swap"], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
