"""A phone's pairing code compared on both screens (components/muse/muse_ble.c): who may say it matches, and when."""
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


class CompareTests(unittest.TestCase):
    def test_answers(self):
        source = (ROOT / "components/muse/muse_ble.c").read_text()
        cut = source[source.index("static void set_passkey("):source.index("void muse_ble_apply(void)")]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "ble_compare.inc").write_text(cut)
            binary = Path(tmp) / "compare"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", tmp, str(ROOT / "tests/muse_ble_compare_harness.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
