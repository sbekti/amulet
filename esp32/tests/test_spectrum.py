"""The spectrum's signal maths (components/muse/muse_spectrum_dsp.c) on the host, with known signals."""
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


class SpectrumTest(unittest.TestCase):
    def test_signal_maths(self):
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*cc, "-std=gnu11", "-g", "-O2", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-function", f"-I{MUSE}", f"-I{ROOT / 'tests'}", ROOT / "tests/spectrum_dsp_harness.c",
                            MUSE / "muse_spectrum_dsp.c", MUSE / "muse_fft.c", "-o", f"{tmp}/spectrum", "-lm"], check=True)
            run = subprocess.run([f"{tmp}/spectrum"], capture_output=True, text=True, timeout=300)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
