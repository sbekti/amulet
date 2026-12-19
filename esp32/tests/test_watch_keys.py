"""The watch keyboard's pages (muse_watch_keys.h): full rows, one key's controls each, and every printable character."""
import os
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

# What the header needs of LVGL, with its values (lv_buttonmatrix.h, lv_keyboard.h, lv_symbol_def.h).
LVGL = r"""#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t lv_buttonmatrix_ctrl_t;
#define LV_BUTTONMATRIX_CTRL_HIDDEN 0x0010
#define LV_BUTTONMATRIX_CTRL_NO_REPEAT 0x0020
#define LV_BUTTONMATRIX_CTRL_CHECKED 0x0100
#define LV_BUTTONMATRIX_CTRL_CLICK_TRIG 0x0200
#define LV_KEYBOARD_CTRL_BUTTON_FLAGS \
    (LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG | LV_BUTTONMATRIX_CTRL_CHECKED)
#define LV_SYMBOL_BACKSPACE "\xEF\x95\x9A"
#define LV_SYMBOL_OK "\xEF\x80\x8C"
"""


class WatchKeysTests(unittest.TestCase):
    def test_pages(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "lvgl.h").write_text(LVGL)
            binary = Path(tmp) / "keys"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", tmp, "-I", str(ROOT / "components/muse"),
                str(ROOT / "tests/watch_keys_harness.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
