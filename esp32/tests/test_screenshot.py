"""Screenshots (muse_screenshot.c), with ESP-IDF's own FatFs, a card in memory, and this computer's zlib for the ROM's."""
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
MUSE = ROOT / "components/muse"
STAND_INS = {
    "lvgl.h": "#pragma once\n#include <stdint.h>\n#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))\n"
              "typedef struct { struct { int w, h; } header; uint8_t *data; } lv_draw_buf_t;\n"
              "void lv_draw_buf_destroy(lv_draw_buf_t *);\n",
    "muse_ui.h": '#include "lvgl.h"\nlv_draw_buf_t *muse_ui_capture(void);\n',
    "muse_app_view.h": "void muse_app_view_lock(void);\nvoid muse_app_view_unlock(void);\n",
    "muse_clock.h": "#include <stdbool.h>\n#include <time.h>\nbool muse_clock_local(struct tm *);\n",
    "muse_passcode_ui.h": "void muse_passcode_ui_toast(const char *);\n",
    "muse_settings_ui.h": "#include <stdbool.h>\nbool muse_settings_private_screen(void);\n",
    "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
}


class ScreenshotTest(unittest.TestCase):
    def test_saving(self):
        idf = os.environ.get("IDF_PATH")
        if not idf:
            self.skipTest("needs ESP-IDF's FatFs (IDF_PATH)")
        fatfs = Path(idf) / "components/fatfs"
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in STAND_INS.items():
                (Path(tmp) / name).write_text(text)
            for name in ("muse_screenshot.c", "muse_screenshot.h", "muse_card.c", "muse_card.h", "muse_png.c", "muse_png.h"):
                (Path(tmp) / name).write_text((MUSE / name).read_text())   # beside the stand-ins they include
            includes = [tmp, ROOT / "tests/png_fakes", ROOT / "tests/music_fakes", ROOT / "tests", fatfs / "src",
                        fatfs / "diskio", fatfs]
            flags = ["-std=gnu11", "-g", *sanitizer_flags(), "-include", "sdkconfig.h", *(f"-I{path}" for path in includes)]
            subprocess.run([*cc, *flags, "-w", "-c", fatfs / "src/ff.c", fatfs / "src/ffunicode.c", fatfs / "diskio/diskio.c"],
                           cwd=tmp, check=True)
            subprocess.run([*cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                            "-Wno-missing-field-initializers", ROOT / "tests/screenshot_harness.c",
                            *(f"{tmp}/muse_{name}.c" for name in ("screenshot", "card", "png")), *Path(tmp).glob("*.o"),
                            "-o", f"{tmp}/screenshot", "-lz", "-lpthread"], check=True)
            run = subprocess.run([f"{tmp}/screenshot"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
