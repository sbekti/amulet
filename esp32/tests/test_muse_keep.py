"""The time the charm keeps for apps that have closed (muse_keep.c): ringing, the home screen's pick, restarts."""
import os
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

TESTS = Path(__file__).resolve().parent


class KeepTests(unittest.TestCase):
    def test_kept_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "keep"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-DLINK_FAKE_CUSTOM_TIMER", "-DEXT_RAM_BSS_ATTR=",
                "-I", str(TESTS / "link_fakes"), "-I", str(TESTS.parent / "simulator/compat"),
                "-I", str(TESTS.parent / "components/muse"), str(TESTS / "muse_keep_harness.c"), str(TESTS.parent / "components/muse/muse_tz.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
