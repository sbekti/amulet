"""The dim state's rule (muse_ambient_core.c): which look at the timeout, or dark; Never's minute."""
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


class AmbientTests(unittest.TestCase):
    def test_dim_or_dark(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "ambient"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", str(MUSE), str(ROOT / "tests/ambient_harness.c"),
                str(MUSE / "muse_ambient_core.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            for line in ("an opted-in app dims with its own look", "keep-awake apps, or any while the screen stays on, get the clock",
                         "a screen that stays on without an app dims to the clock", "anything else goes dark",
                         "Never means a minute"):
                self.assertIn(line, run.stdout)


if __name__ == "__main__":
    unittest.main()
