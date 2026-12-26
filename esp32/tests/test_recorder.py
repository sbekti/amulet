"""The recorder (components/muse/muse_recorder.c) on the host, with ESP-IDF's own FatFs and a FAT32 card in memory."""
import array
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
COMPONENTS = ROOT / "components"


class RecorderTest(unittest.TestCase):
    def test_recorder(self):
        idf = os.environ.get("IDF_PATH")
        if not idf or not shutil.which("ffmpeg"):
            self.skipTest("needs ESP-IDF's FatFs (IDF_PATH) and ffmpeg")
        fatfs = Path(idf) / "components/fatfs"
        cc = shlex.split(os.environ.get("CC", "cc"))
        sources, defines, includes = opus_build()
        flags = ["-std=gnu11", "-g", "-O1", *sanitizer_flags(), "-include", "sdkconfig.h", "-DCONFIG_MUSE_CLIP=1", "-DCONFIG_MUSE_RECORDER=1",
                 *(f"-I{path}" for path in (ROOT / "tests/music_fakes", COMPONENTS / "muse", OPUS / "include",
                                            COMPONENTS / "capabilities_registry/include", fatfs / "src", fatfs / "diskio", fatfs))]
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*cc, *flags, *(f"-D{d}" for d in defines), *(f"-I{i}" for i in includes), "-w", "-c", *sources, OPUS / "mg_opus.c",
                            OPUS / "ogg_opus.c", fatfs / "src/ff.c", fatfs / "src/ffunicode.c", fatfs / "diskio/diskio.c"], cwd=tmp, check=True)
            subprocess.run([*cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-missing-field-initializers",
                            ROOT / "tests/recorder_harness.c", COMPONENTS / "muse/muse_card.c", COMPONENTS / "muse/muse_spk_dsp.c", *Path(tmp).glob("*.o"), "-o", f"{tmp}/recorder",
                            "-lm", "-lpthread"], check=True)
            run = subprocess.run([f"{tmp}/recorder", f"{tmp}/out.opus"], capture_output=True, text=True, timeout=120)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)
            heard = subprocess.run(["ffmpeg", "-v", "warning", "-i", f"{tmp}/out.opus", "-ar", "16000", "-f", "s16le", "-"],
                                   check=True, capture_output=True)
            self.assertEqual(heard.stderr, b"")
            self.assertAlmostEqual(len(heard.stdout) / 32000, 40.5, delta=0.03)
            peak = max(array.array("h", heard.stdout[-32000 * 5:-32000]))   # from 800: louder, and never too loud
            self.assertTrue(10000 < peak < 30000, peak)


if __name__ == "__main__":
    unittest.main()
