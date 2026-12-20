"""Compare deterministic Settings frames and query the labels that make each screen usable."""
import argparse
import re
from pathlib import Path
import subprocess
import tempfile

from bench.charm import Charm

TOOLS = Path(__file__).resolve().parent
BUILD = TOOLS.parents[1] / "esp32/simulator/build"
GOLDENS = TOOLS / "hil/goldens"
SCENES = {
    "settings": "Settings", "wifi": "Other Network", "display": "Brightness",
    "developer": "Server Address", "reset": "Cancel", "available": "Download & Install",
    "download": "Downloading 42%", "verify": "Verifying update...", "current": "Up to date",
    "failed": "Try Again",
}


def check(scene, text, update):
    from PIL import Image

    with tempfile.TemporaryDirectory() as tmp:
        frame = Path(tmp) / "frame.ppm"
        with subprocess.Popen([BUILD / "amulet_settings", "480", "480", "0", "2.16", scene, frame],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
            def send(line):
                print(line, file=proc.stdin, flush=True)

            def expect(pattern, timeout):
                for line in proc.stdout:
                    if match := re.search(pattern, line):
                        return match
                raise AssertionError(f"{scene} stopped before returning its layout")

            charm = Charm(send, expect)
            try:
                items = charm.ui(text=text).find()
                assert charm.size == (480, 480) and len(items) == 1, (scene, items)
                if scene == "wifi":
                    assert items[0]["h"] <= 36, "Other Network wrapped"
            finally:
                proc.stdin.close()
        assert proc.returncode == 0, scene
        actual = Image.open(frame).convert("RGB")
        golden = GOLDENS / f"{scene}.png"
        if update:
            GOLDENS.mkdir(exist_ok=True)
            actual.save(golden)
        elif actual != Image.open(golden).convert("RGB"):
            out = BUILD / golden.name
            actual.save(out)
            raise AssertionError(f"{scene} changed. Inspect {out} against {golden}")
        print(f"OK {scene}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--update-goldens", action="store_true")
    options = parser.parse_args()
    for scene, label in SCENES.items():
        check(scene, label, options.update_goldens)
