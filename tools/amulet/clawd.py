"""Build Clawdmeter with the official Clawd and Codex pet, for your own charm only: `amulet clawd`.

The art is Anthropic's and OpenAI's. It is downloaded here, packed small, and never belongs in this repository or the
App Store. The app has an ID of its own, so the App Store leaves it alone.
"""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import zlib

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
CLAWD = ("https://raw.githubusercontent.com/HermannBjorgvin/Clawdmeter/8581d0ac5b65b9f9407414a03b048076ca505861/"
         "firmware/src/splash_animations.h", "e890a89876f88c62505d3ec8b483d74a53fbacc265618973684329757c60572b")
CODEX = ("https://persistent.oaistatic.com/codex/pets/v1/codex-spritesheet-v4.webp",
         "5cd7af9cfeae88fe9c6e47a72460e0dc4c6fb04baf7fdc6cca14a212f0bf44d1")
# What each scene is for (apps/clawdmeter/character.h).
CLAWD_SCENES = {
    "magnifier": "IDLE", "laptop": "WORKING", "dancing": "WORKING", "skateboard": "WORKING", "soccer": "WORKING",
    "racing car": "FAST", "sailing scene": "FAST", "jumping happy": "HAPPY", "jumping": "HELLO", "waving": "NEEDED",
    "pointing": "NEEDED", "walking": "WALK",
}
# Rows of the pet's sheet, with their frames and timing in ms (codex-rs/tui/src/pets/model.rs in openai/codex).
CODEX_SCENES = [
    ("IDLE", 0, [1680, 660, 660, 840, 840, 1920]), ("WORKING", 7, [120] * 5 + [220]), ("FAST", 1, [120] * 7 + [220]),
    ("USED_UP", 5, [140] * 7 + [240]), ("HAPPY", 4, [140] * 4 + [280]), ("HELLO", 3, [140] * 3 + [280]),
    ("NEEDED", 6, [150] * 5 + [260]),
]
FRAME_W, FRAME_H, STEP = 192, 208, 4   # the pet's frame, and how many of its pixels make one here
COLORS, EYES = 5, (128, 240, 248)   # the pet's, and one that is too rare to make that count


def fetch(source, cache):
    url, digest = source
    file = cache / digest
    if not file.exists():
        cache.mkdir(parents=True, exist_ok=True)
        data = subprocess.run(["curl", "-fsSL", "--max-time", "60", url], check=True, stdout=subprocess.PIPE).stdout
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit(f"{url} has changed. Check it, then update its SHA-256 here.")
        file.write_bytes(data)
    return file


def clawd(header):
    """Each scene as (use, x, y, w, frames, holds, loop, palette). A frame is its cells, row by row; 0 is empty."""
    text = header.read_text()

    def numbers(name):
        values = re.search(rf" {name}\[\d+\] = \{{(.*?)\}};", text, re.DOTALL)[1]
        return [int(n, 0) for n in values.split(",") if n.strip()]

    for name, use in CLAWD_SCENES.items():
        fields = re.search(rf'\{{"{name}", "\w+", (.*?)\}}', text)[1].split(", ")
        w, h, x, y, count, first, last, colors = map(int, fields[:8])
        cells = numbers(fields[9])
        frames = [cells[i * w * h:(i + 1) * w * h] for i in range(count)]
        yield use, x, y, w, frames, numbers(fields[10]), (first, last), numbers(fields[8])[:colors + 1]


def codex(sheet):
    image = Image.open(sheet).convert("RGBA")
    small = image.resize((image.width // STEP, image.height // STEP), Image.Resampling.NEAREST)
    w, h = FRAME_W // STEP, FRAME_H // STEP
    parts = [[small.crop((i * w, row * h, (i + 1) * w, (row + 1) * h)) for i in range(len(holds))]
             for _, row, holds in CODEX_SCENES]
    solid = [[p.getchannel("A").point(lambda a: 255 if a >= 128 else 0) for p in frames] for frames in parts]
    boxes = [mask.getbbox() for frames in solid for mask in frames]
    left, top = min(b[0] for b in boxes), min(b[1] for b in boxes)
    right, bottom = max(b[2] for b in boxes), max(b[3] for b in boxes)
    raw = b"".join(f.tobytes() for frames in parts for f in frames)
    seen = b"".join(raw[i:i + 3] for i in range(0, len(raw), 4) if raw[i + 3] >= 128)
    strip = Image.frombytes("RGB", (len(seen) // 3, 1), seen)
    rgb = [*strip.quantize(COLORS, dither=Image.Dither.NONE).getpalette()[:COLORS * 3], *EYES]
    palette = Image.new("P", (1, 1))
    palette.putpalette(rgb)
    colors = [0] + [(r >> 3) << 11 | (g >> 2) << 5 | b >> 3 for r, g, b in zip(rgb[::3], rgb[1::3], rgb[2::3])]
    for (use, _, holds), frames, masks in zip(CODEX_SCENES, parts, solid):
        cells = []
        for frame, mask in zip(frames, masks):
            indexed = frame.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE)
            box = (left, top, right, bottom)
            cells.append([i + 1 if m else 0 for i, m in zip(indexed.crop(box).tobytes(), mask.crop(box).tobytes())])
        yield use, (55 - (right - left)) // 2, 0, right - left, cells, holds, (0, len(holds) - 1), colors


def deflate(data):
    """A raw DEFLATE stream (RFC 1951)."""
    streams = []
    for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED, zlib.Z_RLE):
        packer = zlib.compressobj(9, zlib.DEFLATED, -15, 9, strategy)
        streams.append(packer.compress(data) + packer.flush())
    return min(streams, key=len)


def header(accounts):
    lines, scenes, room, total = [], [], 0, 0
    for account, found in accounts:
        shared = {}
        for use, x, y, w, frames, holds, (first, last), palette in found:
            unique = []
            for frame in frames:
                if frame not in unique:
                    unique.append(frame)
            cells = [c for frame in unique for c in frame]
            data = bytes(low | high << 4 for low, high in zip(cells[::2], [*cells[1::2], 0]))
            packed = deflate(data)
            n = len(scenes)
            colors = shared.setdefault(tuple(palette), f"colors{n}")
            if colors == f"colors{n}":
                lines.append(f"static const unsigned short {colors}[] = {{{','.join(map(str, palette))}}};")
            steps = [n for frame, hold in zip(frames, holds) for n in (unique.index(frame), round(hold / 10))]
            lines.append(f"static const unsigned char steps{n}[] = {{{','.join(map(str, steps))}}};")
            lines.append(f"static const unsigned char packed{n}[] = {{{','.join(map(str, packed))}}};")
            fields = [account, use, x, y, w, len(frames[0]) // w, len(frames), first, last, colors, f"steps{n}",
                      f"packed{n}"]
            scenes.append(f"    {{{', '.join(map(str, fields))}}},")
            room = max(room, len(data))
            total += len(packed)
            print(f"{account.lower():7}{use.lower():9}{len(frames):3} frames {len(packed):5} bytes")
    print(f"{total} bytes of art, unpacked one scene at a time into {room}")
    return "\n".join(["/* Generated by tools/amulet/clawd.py. Not to be published. */", *lines,
                      f"static unsigned char cells[{room}];",
                      "static const struct scene scenes[] = {", *scenes, "};", ""])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path, help="the folder to make the app's source in, named after its ID")
    parser.add_argument("--cache", type=Path, required=True, help="where the downloaded art stays")
    args = parser.parse_args()
    args.app.mkdir(parents=True, exist_ok=True)
    (args.app / "art.h").write_text(header([("CLAUDE", clawd(fetch(CLAWD, args.cache))),
                                            ("CODEX", codex(fetch(CODEX, args.cache)))]))
    (args.app / f"{args.app.name}.c").write_text(
        f'#define APP_ID "{args.app.name}"\n#define ART "{(args.app / "art.h").resolve()}"\n'
        f'#include "{ROOT / "apps/clawdmeter/clawdmeter.c"}"\n')


if __name__ == "__main__":
    main()
