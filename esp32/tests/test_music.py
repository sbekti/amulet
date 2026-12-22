"""The music player (components/muse/muse_music.c) on the host, with ESP-IDF's own FatFs and a FAT32 card in memory."""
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
COMPONENTS = ROOT / "components"


class MusicTest(unittest.TestCase):
    def test_player(self):
        idf = os.environ.get("IDF_PATH")
        if not idf:
            self.skipTest("needs ESP-IDF's FatFs (IDF_PATH)")
        fatfs = Path(idf) / "components/fatfs"
        cc = shlex.split(os.environ.get("CC", "cc"))
        includes = [ROOT / "tests/music_fakes", COMPONENTS / "muse", COMPONENTS / "minimp3/include",
                    COMPONENTS / "capabilities_registry/include", fatfs / "src", fatfs / "diskio", fatfs]
        flags = ["-std=gnu11", "-g", "-O1", *sanitizer_flags(), "-include", "sdkconfig.h",
                 *(f"-I{path}" for path in includes)]
        with tempfile.TemporaryDirectory() as tmp:
            others = [fatfs / "src/ff.c", fatfs / "src/ffunicode.c", fatfs / "diskio/diskio.c",
                      fatfs / "port/linux/ffsystem.c", COMPONENTS / "muse/muse_text.c", COMPONENTS / "minimp3/src/minimp3.c"]
            subprocess.run([*cc, *flags, "-w", "-c", *others], cwd=tmp, check=True)
            subprocess.run([*cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                            "-Wno-missing-field-initializers",
                            ROOT / "tests/music_harness.c", *Path(tmp).glob("*.o"), "-o", f"{tmp}/music", "-lm", "-lpthread"],
                           check=True)
            run = subprocess.run([f"{tmp}/music", COMPONENTS / "muse/test_reply.mp3"], capture_output=True, text=True,
                                 timeout=300)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
