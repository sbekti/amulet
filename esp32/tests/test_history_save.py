"""The usage history's copy on the microSD card (muse_history_save.c), with ESP-IDF's own FatFs and a card in memory."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"


class HistorySaveTest(unittest.TestCase):
    def test_batches(self):
        idf = os.environ.get("IDF_PATH")
        if not idf:
            self.skipTest("needs ESP-IDF's FatFs (IDF_PATH)")
        fatfs = Path(idf) / "components/fatfs"
        cc = shlex.split(os.environ.get("CC", "cc"))
        includes = [ROOT / "tests/music_fakes", ROOT / "tests", fatfs / "src", fatfs / "diskio", fatfs]
        with tempfile.TemporaryDirectory() as tmp:
            flags = ["-std=gnu11", "-g", *sanitizer_flags(), "-include", "sdkconfig.h", "-DCONFIG_MUSE_CHARM_UI=1",
                     f"-I{tmp}", *(f"-I{path}" for path in includes)]
            for name in ("muse_history.h", "muse_history_save.c", "muse_card.c", "muse_card.h"):
                (Path(tmp) / name).write_text((MUSE / name).read_text())   # beside the stand-ins they include
            (Path(tmp) / "muse_state.h").write_text("typedef int muse_power_t;\n")
            (Path(tmp) / "muse_settings.h").write_text(
                "#include <stdbool.h>\nbool muse_settings_history_card(void);\nint muse_settings_history_kb(void);\n")
            (Path(tmp) / "muse_clock.h").write_text("#include <stdbool.h>\n#include <time.h>\nbool muse_clock_local(struct tm *);\n")
            (Path(tmp) / "esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
            subprocess.run([*cc, *flags, "-w", "-c", fatfs / "src/ff.c", fatfs / "src/ffunicode.c", fatfs / "diskio/diskio.c"],
                           cwd=tmp, check=True)
            subprocess.run([*cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                            "-Wno-missing-field-initializers", ROOT / "tests/history_save_harness.c",
                            f"{tmp}/muse_card.c", *Path(tmp).glob("*.o"), "-o", f"{tmp}/save", "-lpthread"], check=True)
            run = subprocess.run([f"{tmp}/save"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
