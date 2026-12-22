"""The App Store's downloads (components/muse_apps/muse_apps_online.c) on the host, against a scripted server."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_cjson import cjson_dir, require_cjson  # noqa: E402
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
APPS = ROOT / "components/muse_apps"


class AppOnlineTest(unittest.TestCase):
    def test_downloads(self):
        cc = shlex.split(os.environ.get("CC", "cc"))
        if not cc or shutil.which(cc[0]) is None:
            raise unittest.SkipTest("C compiler not available")
        cjson = require_cjson(cjson_dir())
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "app_online"
            includes = [cjson, ROOT / "tests/app_online_fakes", ROOT / "tests/app_store_fakes",
                        ROOT / "simulator/tests/apps_lvgl_fakes", APPS, ROOT / "components/muse",
                        ROOT / "components/capabilities_registry/include"]
            build = subprocess.run(
                [*cc, "-std=c11", "-D_DEFAULT_SOURCE", "-DCONFIG_MUSE_APPS_ONLINE=1", "-Wall", "-Wextra", "-Werror",
                 *sanitizer_flags(), *(f"-I{path}" for path in includes),
                 ROOT / "tests/app_online_harness.c", APPS / "muse_apps_online.c", APPS / "muse_apps_catalog.c",
                 APPS / "muse_apps_icons.c", cjson / "cJSON.c", "-lm", "-o", binary],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([binary], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
