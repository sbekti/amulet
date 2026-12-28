import pathlib
import shlex
import subprocess
import tempfile
import unittest

from test_spectrum import sanitizer_flags

ROOT = pathlib.Path(__file__).resolve().parent.parent
MUSE = ROOT / "components/muse"


class RadioTest(unittest.TestCase):
    def test_util(self):
        cc = shlex.split("cc")
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*cc, "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror",
                            f"-I{MUSE}", ROOT / "tests/radio_util_harness.c", MUSE / "muse_radio_util.c",
                            "-o", f"{tmp}/radio"], check=True)
            run = subprocess.run([f"{tmp}/radio"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
