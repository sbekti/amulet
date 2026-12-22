"""The charm's three buttons (muse_charm_buttons.c): what each does on every screen, and what a hold does."""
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


class CharmButtonsTests(unittest.TestCase):
    def test_layout(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "buttons"
            # The edges' names alone: the header they're in needs ESP-IDF.
            names = [line for line in (MUSE / "muse_board.h").read_text().splitlines()
                     if line.startswith("#define MUSE_BTN_")]
            (Path(tmp) / "muse_board.h").write_text("\n".join(names) + "\n")
            for name in ("muse_charm_buttons.h", "muse_charm_buttons.c"):
                (Path(tmp) / name).write_text((MUSE / name).read_text())
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", tmp, str(ROOT / "tests/charm_buttons_harness.c"),
                str(Path(tmp) / "muse_charm_buttons.c"), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
