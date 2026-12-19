"""The burn-in guard's pixel orbit (muse_orbit_core.c): its bounds, steps and balance."""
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


class OrbitTests(unittest.TestCase):
    def test_orbit_walk(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "orbit"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", str(MUSE), str(ROOT / "tests/orbit_harness.c"),
                str(MUSE / "muse_orbit_core.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            for line in ("within the radius, one pixel a step, no place twice",
                         "as long on each side of the face's place", "the walk repeats"):
                self.assertIn(line, run.stdout)


if __name__ == "__main__":
    unittest.main()
