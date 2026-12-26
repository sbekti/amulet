"""The system's swipes (muse_nav_core.c): edge, distance, angle, direction."""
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


class NavTests(unittest.TestCase):
    def test_swipes(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "nav"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", str(MUSE), str(ROOT / "tests/nav_harness.c"),
                str(MUSE / "muse_nav_core.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            for line in ("the home swipe needs the edge, the distance and the angle",
                         "Quick Settings comes down from the top edge, on the face as in an app",
                         "a swipe seen late counts from where it landed", "edge tap stays the app's",
                         "the face opens the apps on a swipe up, not sideways",
                         "the face takes a swipe left or right, an app keeps its own",
                         "Quick Settings closes on a swipe up, or right as back"):
                self.assertIn(line, run.stdout)


if __name__ == "__main__":
    unittest.main()
