"""Auto-rotate's pose rules (muse_orient_core.c): tilt, hold, flat and the diagonal, sample gaps, the clock's wrap."""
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


class OrientTests(unittest.TestCase):
    def test_pose_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "orient"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", str(MUSE), str(ROOT / "tests/orient_harness.c"),
                str(MUSE / "muse_orient_core.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            for line in ("each edge down: its turn after the hold", "brief tilt: no turn", "flat keeps the turn",
                         "diagonal: no turn", "interrupted hold starts again", "gap: the hold starts again",
                         "clock wrap", "pickup: the turn at once", "reset to the turn on show"):
                self.assertIn(line, run.stdout)


if __name__ == "__main__":
    unittest.main()
