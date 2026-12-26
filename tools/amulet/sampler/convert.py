"""Build Sampler with recordings of your own, for your own charm only: `amulet sampler`.

They stay in ~/.local/share/amulet/sampler and never belong in this repository or the App Store. The app has an ID of its own, so
the App Store leaves it alone.

Each file is a pad named after it ("01 DJ Horn.wav" is "DJ Horn"), in the order of the file names. Or pads.csv beside them lists the
pads: file,name,icon,seconds. The icon is a word of apps/sampler/icons.h or a PNG beside the table. The last column, the most to keep,
may be empty.
"""
import argparse
import csv
import io
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np
from PIL import Image

from make_sounds import RATE, array, encode, fade, header, master

ROOT = Path(__file__).resolve().parents[3]
KINDS = {".wav", ".mp3", ".flac", ".ogg", ".m4a", ".aif", ".aiff"}
LONGEST = 30                # seconds
SILENCE = 0.006             # of the loudest sample: -44 dB
CLIP_MAX = 64 * 1024        # sound_play's limit
ALL_MAX = 352 * 1024        # an app can be 384 KB, code and icons included
BITRATES = ("32k", "28k", "24k", "20k", "18k", "16k")     # the best that fits
ICON = 48                   # pixels a side, as icons.h
PADS_MAX = 60               # in rows of two: a box in an app is 4096 pixels high at most
LABEL_MAX = 11              # letters that fit on a pad


def picture(file):
    """An image as a pad's icon: a PNG without the empty border."""
    image = Image.open(file).convert("RGBA")
    image = image.crop(image.getchannel("A").getbbox())
    image.thumbnail((ICON, ICON), Image.Resampling.LANCZOS)
    out = io.BytesIO()
    image.save(out, "PNG", optimize=True)
    return out.getvalue()


def decode(file):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", file, "-map", "0:a:0", "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
                         check=True, stdout=subprocess.PIPE).stdout
    return np.frombuffer(raw, "<f4").astype(float)


def trim(x, longest):
    """Without the silence around it, and no longer than `longest` seconds."""
    loud = np.flatnonzero(np.abs(x) > SILENCE * np.abs(x).max())
    if not len(loud):
        raise SystemExit("There is no sound in it.")
    x = x[max(0, loud[0] - RATE // 200):loud[-1] + RATE // 50]
    most = int(longest * RATE)
    return fade(x[:most], 0.002, 0.4 if len(x) > most else 0.02)


def listed(folder):
    """(file, name, icon, seconds) for each pad."""
    table = folder / "pads.csv"
    if table.exists():
        return [(folder / row["file"], row["name"], row["icon"], float(row["seconds"] or LONGEST))
                for row in csv.DictReader(table.read_text().splitlines())]
    files = sorted(f for f in folder.iterdir() if f.suffix.lower() in KINDS)
    names = [re.sub(r"^\d+[ ._-]*", "", f.stem).replace("_", " ").strip() or f.stem for f in files]
    return [(f, name, name, LONGEST) for f, name in zip(files, names)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("folder", type=Path)
    parser.add_argument("app", type=Path, help="the folder to make the app's source in, named after its ID")
    options = parser.parse_args()
    pads = listed(options.folder)
    if not pads:
        raise SystemExit(f"No recordings in {options.folder}.")
    if len(pads) > PADS_MAX:
        raise SystemExit(f"{len(pads)} recordings, and Sampler has room for {PADS_MAX}.")
    sounds = [master(trim(decode(file), seconds)) for file, _, _, seconds in pads]
    pictures = {icon: picture(options.folder / icon) for _, _, icon, _ in pads if icon.lower().endswith(".png")}
    with tempfile.TemporaryDirectory() as tmp:
        for bitrate in BITRATES:
            clips = [encode(sound, Path(tmp) / "clip", bitrate) for sound in sounds]
            total = sum(map(len, clips)) + sum(map(len, pictures.values()))
            print(f"{bitrate}: {total} B of {ALL_MAX}")
            if total <= ALL_MAX:
                break
        else:
            raise SystemExit("Too much for one app. Shorten or remove some.")
    arrays, rows = [], []
    for i, ((file, name, icon, _), sound, clip) in enumerate(zip(pads, sounds, clips)):
        if len(clip) > CLIP_MAX:
            raise SystemExit(f"{file.name} takes {len(clip)} B, over the {CLIP_MAX} B of one sound.")
        name, icon = (re.sub(r'[^ -~]|["\\\\]', "", text) for text in (name, icon))
        arrays.append(array(f"sound_{i}", clip))
        image = pictures.get(pads[i][2])
        png = "0, 0"
        if image:
            arrays.append(array(f"image_{i}", image))
            png = f"image_{i}, sizeof image_{i}"
        rows.append(f'    {{"{name}", "{icon}", sound_{i}, sizeof sound_{i}, {png}}},\n')
        print(f"{name:12} {len(sound) / RATE:5.2f} s {len(clip):6} B{'  name may not fit' * (len(name) > LABEL_MAX)}")
    options.app.mkdir(parents=True, exist_ok=True)
    (options.app / "sounds.h").write_text("/* Made by tools/amulet/sampler/convert.py. Not to be published. */\n" + header(arrays, rows))
    (options.app / f"{options.app.name}.c").write_text(
        f'#define APP_ID "{options.app.name}"\n#define SOUNDS "{(options.app / "sounds.h").resolve()}"\n'
        f'#include "{ROOT / "apps/sampler/sampler.c"}"\n')


if __name__ == "__main__":
    main()
