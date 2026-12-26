"""The settings that are read from flash each time (components/muse/muse_settings.c) on the host: the address of the computer Clawdmeter
asks, and what the swipes on Home open."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402
from test_muse_ptt_ui import FAKE_HEADERS, LINK_GC  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"


class KeptTextSettings(unittest.TestCase):
    def test_typed_and_kept(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp)
            for source in [*MUSE.glob("*.h"), MUSE / "muse_settings.c", ROOT / "tests/muse_ptt_ui_fakes.h"]:
                shutil.copy(source, stage)
            for name in FAKE_HEADERS:
                (stage / name).parent.mkdir(parents=True, exist_ok=True)
                (stage / name).write_text('#include "muse_ptt_ui_fakes.h"\n')
            (stage / "sdkconfig.h").write_text("#define CONFIG_MUSE_DEFAULT_VOLUME 20\n"
                                               "#define CONFIG_MUSE_APPS_ONLINE 1\n"
                                               "#define CONFIG_MUSE_APPS_NAV 1\n")
            build = subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-unused-function",
                 "-Wno-unused-variable",
                 "-DESP_ERR_INVALID_ARG=0x102", "-ffunction-sections", "-fdata-sections", *LINK_GC, *sanitizer_flags(),
                 "-include", ROOT / "tests/host_compat.h", f"-I{tmp}", ROOT / "tests/kept_text_settings_harness.c",
                 "-o", stage / "settings"], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([stage / "settings"], capture_output=True, text=True)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
