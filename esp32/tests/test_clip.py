"""The clip player (components/muse/muse_clip.c) and the .opus files it reads (components/libopus/ogg_opus.c) on the host."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402
from test_mg_ble import OPUS, opus_build  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=gnu11", "-g", "-O1", *sanitizer_flags()]


def tone(path, application):
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "sine=700:r=16000:d=1,volume=4", "-c:a", "libopus",
                    "-application", application, "-b:a", "16k", path], check=True)
    return path


@unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg to make its files")
class ClipTest(unittest.TestCase):
    def run_harness(self, tmp, *args):
        run = subprocess.run([f"{tmp}/harness", *args], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout

    def test_player(self):
        sources, defines, includes = opus_build()
        with tempfile.TemporaryDirectory() as tmp:
            library = [*(f"-D{d}" for d in defines), *(f"-I{i}" for i in includes)]
            subprocess.run([*CC, *FLAGS, *library, "-w", "-c", *sources, OPUS / "mg_opus.c", OPUS / "ogg_opus.c"], cwd=tmp, check=True)
            subprocess.run([*CC, *FLAGS, "-DCONFIG_MUSE_CLIP=1", "-Wall", "-Wextra", "-Werror",
                            *(f"-I{path}" for path in (ROOT / "tests/clip_fakes", ROOT / "tests/music_fakes", ROOT / "components/muse",
                                                       OPUS / "include")),
                            ROOT / "tests/clip_harness.c", *Path(tmp).glob("*.o"), "-o", f"{tmp}/harness", "-lm", "-lpthread"], check=True)
            files = tone(f"{tmp}/music.opus", "lowdelay"), tone(f"{tmp}/speech.opus", "voip")
            self.assertEqual(self.run_harness(tmp, *files), "ok\n")

    def test_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*CC, *FLAGS, "-Wall", "-Wextra", "-Werror", f"-I{OPUS / 'include'}", ROOT / "tests/ogg_opus_harness.c",
                            OPUS / "ogg_opus.c", "-o", f"{tmp}/harness"], check=True)
            self.assertRegex(self.run_harness(tmp, tone(f"{tmp}/music.opus", "lowdelay")), r"^5[01] packets, 48000 samples after \d+\n$")


if __name__ == "__main__":
    unittest.main()
