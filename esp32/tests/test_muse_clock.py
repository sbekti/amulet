"""The wall clock (components/muse/muse_clock.c): a phone's time and zone, network time, and when a face shows it."""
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


class ClockTests(unittest.TestCase):
    def test_clock(self):
        source = (ROOT / "components/muse/muse_clock.c").read_text()
        cut = source[source.index("static const char *TAG"):]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "clock.inc").write_text(cut)
            binary = Path(tmp) / "clock"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", tmp, "-I", str(ROOT / "components/muse"), str(ROOT / "tests/muse_clock_harness.c"), str(ROOT / "components/muse/muse_tz.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
