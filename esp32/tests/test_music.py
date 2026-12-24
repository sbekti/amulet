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
        decoder = ROOT / "managed_components/lvgl__lvgl/src/libs/tjpgd"
        if not decoder.exists():
            self.skipTest("needs LVGL's TJpgDec (managed_components, from an idf.py reconfigure)")
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("tjpgd.c", "tjpgd.h", "tjpgdcnf.h"):
                source = (decoder / name).read_text().replace("#define JD_USE_SCALE    0", "#define JD_USE_SCALE    1")
                source = source.replace('#include "../../lvgl_public.h"',
                                        "#define LV_USE_TJPGD 1\n#define LV_STDINT_INCLUDE <stdint.h>")
                (Path(tmp) / name).write_text(source)
            others = [fatfs / "src/ff.c", fatfs / "src/ffunicode.c", fatfs / "diskio/diskio.c",
                      COMPONENTS / "muse/muse_text.c", COMPONENTS / "minimp3/src/minimp3.c"]
            subprocess.run([*cc, *flags, "-w", "-c", *others], cwd=tmp, check=True)
            subprocess.run([*cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                            "-Wno-missing-field-initializers",
                            f"-I{tmp}", ROOT / "tests/music_harness.c", COMPONENTS / "muse/muse_card.c",
                            COMPONENTS / "muse/muse_music_bars.c", COMPONENTS / "muse/muse_fft.c",
                            COMPONENTS / "muse/muse_music_tag.c", *Path(tmp).glob("*.o"), "-o", f"{tmp}/music",
                            "-lm", "-lpthread"],
                           check=True)
            run = subprocess.run([f"{tmp}/music", COMPONENTS / "muse/test_reply.mp3", ROOT / "tests/music_fakes"],
                                 capture_output=True, text=True, timeout=300)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
