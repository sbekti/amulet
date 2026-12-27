"""What the Battery page's charts are made of (muse_usage.c), compiled for the host."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


class MuseUsageTest(unittest.TestCase):
    def test_days_charges_and_shares(self):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["cc", "-std=gnu11", "-g", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(), f"-I{ROOT / 'components/muse'}",
                            ROOT / "tests/muse_usage_harness.c", "-o", f"{tmp}/usage", "-lm"], check=True)
            run = subprocess.run([f"{tmp}/usage"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
