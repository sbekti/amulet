"""Build Bounce with the levels, pictures and sounds of your own copy of Nokia's game: `amulet bounce`.

They stay outside this repository and never belong in it or in the App Store. The game for Series 60 phones comes as a .sis
file, which this reads by itself. Pictures become bytes with a palette of 256 colors, as the charm draws fastest, turned and split
into runs that need only copying. Sounds become Opus.
"""
import argparse
from collections import Counter
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[3]
LEVELS = 21
BITRATE = "24k"
RATE = 16000       # the speaker's usual rate: its codec needn't restart

# The original's names for its sounds (resource 17 of bounce.r01), in its order.
SOUNDS = ["small_bounce", "big_bounce", "Hoopsv3b", "Lifev2a", "Pipesv4", "SmSpikev1a", "Powerupv2a", "Spikev11a", "BncLvlEndv3",
          "BncEndGamev61"]

BLACK, SKY, WHITE = 0x000, 0xADE, 0xFFF

# Each picture's name in bounce.c, its file, and there its number and its mask's (resource 22), then how many ways it is drawn turned. SKY
# in place of a mask: the sky in it is left out, and the app draws that once.
PICTURES = [
    ("BAR", "bounce", 1, None, 1), ("LIFE_ICON", "bounce", 4, 3, 1), ("RING_ICON", "bounce", 6, 5, 1),
    ("BRICK", "brick1", 0, None, 1), ("RUBBER", "obstacle", 9, None, 1), ("WATER", "obstacle", 11, None, 1),
    ("CONVEYOR", "obstacle", 13, None, 1), ("CONVEYOR_2", "obstacle", 14, None, 1), ("CONVEYOR_3", "obstacle", 15, None, 1),
    ("CONVEYOR_BACK", "obstacle", 13, None, -1), ("CONVEYOR_BACK_2", "obstacle", 14, None, -1),
    ("CONVEYOR_BACK_3", "obstacle", 15, None, -1),
    ("EXIT", "obstacle", 0, None, 1), ("GEM", "obstacle", 1, None, 1), ("GEM_2", "obstacle", 2, None, 1),
    ("GEM_3", "obstacle", 3, None, 1), ("GEM_4", "obstacle", 4, None, 1), ("LIFE", "obstacle", 5, None, 1),
    ("STAR", "obstacle", 6, 7, 1), ("CHECKPOINT", "obstacle", 8, None, 1),
    ("MOVING_SPIKE", "obstacle", 10, None, 1), ("PLATFORM", "obstacle", 16, None, 1),
    ("SUCKER", "obstacle", 20, None, 4), ("SUCKER_AIR", "obstacle", 17, SKY, 4), ("SUCKER_AIR_2", "obstacle", 18, SKY, 4),
    ("SUCKER_AIR_3", "obstacle", 19, SKY, 4),
    ("BLOWER", "obstacle", 24, None, 4), ("BLOWER_AIR", "obstacle", 21, SKY, 4), ("BLOWER_AIR_2", "obstacle", 22, SKY, 4),
    ("BLOWER_AIR_3", "obstacle", 23, SKY, 4),
    ("SPIKE", "obstacle", 35, 36, 4), ("BIGGER", "obstacle", 31, 32, 4), ("SMALLER", "obstacle", 33, 34, 4),
    ("INVERSE", "obstacle", 25, 26, 4), ("HACCEL", "obstacle", 27, 28, 4), ("VACCEL", "obstacle", 29, 30, 4),
    # Each ring, and the half that hides the ball: gray once it is collected.
    ("RING", "obstacle", 42, 43, 2), ("RING_FRONT", "obstacle", 42, 44, 2),
    ("RING_DONE", "obstacle", 41, 43, 2), ("RING_DONE_FRONT", "obstacle", 41, 44, 2),
    ("BIG_RING", "obstacle", 38, 39, 2), ("BIG_RING_FRONT", "obstacle", 38, 40, 2),
    ("BIG_RING_DONE", "obstacle", 37, 39, 2), ("BIG_RING_DONE_FRONT", "obstacle", 37, 40, 2),
]
# The ball and the burst one, each in every size: 16 pixels has its own picture, and the others are the one of 24, made smaller.
BALLS = [("BALL", (11, 12), (7, 8)), ("BURST", (13, 14), (9, 10))]
SMALL, BIG = 16, 24
TITLE = ("bounce", 0, None)
TITLE_BALL = (87.2, 71.2, 68.4)     # its middle and radius, with the outline
COLORS = 256

FONT = ROOT / "esp32/components/muse/eink/fonts/montserrat.ttf"     # round, as the letters of the title are
FONT_SIZES = {"small_font": 14, "medium_font": 17, "large_font": 21}
FONT_MARGIN = 3                 # room at each side of a letter, for its edge and what reaches out of its width
LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .,:!?-"
MENU_COLORS = {"MENU_WHITE": 0xFFF, "MENU_LIT": 0xD92, "MENU_GRAY": 0x79C, "MENU_EDGE": 0x004, "MENU_PANEL": 0x24A, "MENU_BLUE": 0x69F}
ICON = 21                       # the size of the menu's icons
DIMMED = 0.3                    # how bright the game stays under a menu


def unpack(sis):
    """The files in a Symbian 6 installer, by their lower-case names. 48 bytes list each: the lengths and places of its name here and
    on the phone, then its packed length, place and length."""
    files = {}
    for at in range(0x72, len(sis), 48):
        _, _, name_len, name_at, packed, start, size, _ = struct.unpack_from("<8I", sis, at)
        name = sis[name_at:name_at + name_len].decode("utf-16-le", "replace")
        if not name.startswith("!:\\") and name[1:3] != ":\\":
            break
        data = sis[start:start + packed]
        files[name.rsplit("\\", 1)[-1].lower()] = data if packed == size else zlib.decompress(data)
    return files


def bitmap(mbm, number):
    """(width, height, pixels) of one bitmap of an .mbm file: 0xRGB, or for a mask whether each pixel shows."""
    table = struct.unpack_from("<I", mbm, 16)[0]
    at = struct.unpack_from("<I", mbm, table + 4 + 4 * number)[0]
    length, _, width, height = struct.unpack_from("<4I", mbm, at)
    depth = struct.unpack_from("<I", mbm, at + 24)[0]
    packing = struct.unpack_from("<I", mbm, at + 36)[0]
    data = mbm[at + 40:at + length]
    if depth == 12:      # runs: 4 bits of length less 1, 12 of color; rows of an even width
        pixels = [word & 0xFFF for word, in struct.iter_unpack("<H", data) for _ in range((word >> 12) + 1)]
        stride = (width + 1) // 2 * 2
        return width, height, [pixels[y * stride + x] for y in range(height) for x in range(width)]
    if depth != 1:
        raise SystemExit(f"A bitmap of {depth} bits is unknown.")
    if packing == 1:     # runs of bytes
        out, i = bytearray(), 0
        while i < len(data):
            n = data[i]
            if n < 128:
                out += data[i + 1:i + 2] * (n + 1)
                i += 2
            else:
                out += data[i + 1:i + 1 + 256 - n]
                i += 257 - n
        data = bytes(out)
    stride = (width + 31) // 32 * 4
    return width, height, [not data[y * stride + x // 8] >> x % 8 & 1 for y in range(height) for x in range(width)]


def rgb565(color):
    r, g, b = ((color >> shift & 15) * 17 for shift in (8, 4, 0))
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def picture(files, file, number, mask):
    """(width, height, pixels), with None where what is behind it shows."""
    width, height, pixels = bitmap(files[f"{file}.mbm"], number)
    if mask == SKY:
        pixels = [p if p != SKY else None for p in pixels]
    elif mask is not None:
        w, h, shown = bitmap(files[f"{file}.mbm"], mask)
        pixels = [p if x < w and y < h and shown[y * w + x] else None for (y, x), p in
                  zip(((y, x) for y in range(height) for x in range(width)), pixels)]
    return width, height, pixels


def turn(image, way):
    """As the original turns what points another way: 1 is a quarter turn and a mirror image (0x2e70), 2 a half turn (0x2f70), and 3 a
    quarter turn back (0x30b0)."""
    w, h, pixels = image
    if way == 0:
        return image
    if way == 2:
        return w, h, pixels[::-1]
    return h, w, [pixels[(h - 1 - x if way == 1 else x) * w + w - 1 - y] for y in range(w) for x in range(h)]


def scale(image, size):
    w, h, pixels = image
    return size, size, [pixels[y * h // size * w + x * w // size] for y in range(size) for x in range(size)]


def palette(images, most, always=()):
    """The colors that the pictures keep, and which of them each color becomes. The original has over 600 of them, most a shade apart:
    one after the other, the color that is missed least goes, and its pixels take the one most like it."""
    use = Counter(dict.fromkeys(always, 1e9))
    for _, (_, _, pixels) in images:
        for color, count in Counter(p for p in pixels if p is not None).items():
            use[color] = max(use[color], count)
    colors = list(use)
    parts = np.array([[c >> 8, c >> 4 & 15, c & 15] for c in colors], float)
    unlike = ((parts[:, None] - parts[None]) ** 2 * [2, 4, 1]).sum(2)     # an eye sees green best and blue least
    weight = np.array([use[c] for c in colors], float)
    kept, distance = np.ones(len(colors), bool), unlike.copy()
    np.fill_diagonal(distance, np.inf)
    while kept.sum() > most:
        nearest = distance.argmin(1)
        loss = np.where(kept, weight * distance[np.arange(len(colors)), nearest], np.inf)
        gone = int(loss.argmin())
        weight[nearest[gone]] += weight[gone]
        kept[gone] = False
        distance[:, gone] = distance[gone] = np.inf
    places = np.flatnonzero(kept)
    return [colors[i] for i in places], {c: int(unlike[i][places].argmin()) for i, c in enumerate(colors)}


def runs(image):
    """For each row the number of runs of pixels that show, then how far each starts after the last one's end, and its length."""
    w, _, pixels = image
    out = []
    for at in range(0, len(pixels), w):
        row, x, found = pixels[at:at + w], 0, []
        while x < w:
            start = next((i for i in range(x, w) if row[i] is not None), w)
            if start == w:
                break
            end = next((i for i in range(start, w) if row[i] is None), w)
            found += [start - x, end - start]
            x = end
        out += [len(found) // 2, *found]
    return out


def cut_out(title):
    """The ball and the letters without the blue around them, which the app fills the screen with: all outside the ball that can be reached
    from the edge over blue, the letters' shadow too. What is around the letters is yellow."""
    width, height, pixels = title
    pixels = list(pixels)
    ball_x, ball_y, radius = TITLE_BALL
    is_around = [(p & 15) >= p >> 8 and math.hypot(i % width - ball_x, i // width - ball_y) > radius for i, p in enumerate(pixels)]
    reached = [i for i in range(width * height) if i % width in (0, width - 1) or i // width in (0, height - 1)]
    while reached:
        at = reached.pop()
        if not is_around[at] or pixels[at] is None:
            continue
        pixels[at] = None
        reached += [at + step for step in (-width, width) if 0 <= at + step < width * height]
        reached += [at + step for step in (-1, 1) if (at + step) // width == at // width and at + step >= 0]
    return width, height, pixels


def font(name, size):
    """Letters without gray, a pixel bolder, and the edge around them: for each a row's runs, as pictures have them."""
    face = ImageFont.truetype(FONT, size)
    ascent, descent = face.getmetrics()
    height, baseline = ascent + descent + 3, ascent + 1
    out, glyphs = [], []
    for code in range(ord(" "), ord("z") + 1):
        letter = chr(code)
        if letter not in LETTERS:
            glyphs.append("{0}")
            continue
        advance = round(face.getlength(letter)) + 1
        image = Image.new("L", (advance + 2 * FONT_MARGIN, height))
        draw = ImageDraw.Draw(image)
        draw.fontmode = "1"
        draw.text((FONT_MARGIN, baseline), letter, font=face, fill=255, anchor="ls")
        body = np.array(image) > 0
        body[:, 1:] |= body[:, :-1].copy()
        edge = np.zeros_like(body)
        for down in (-1, 0, 1, 2):
            for right in (-1, 0, 1):
                edge |= np.roll(body, (down, right), (0, 1))
        for part, mask in (("body", body), ("edge", edge & ~body)):
            shape = [1 if shown else None for shown in mask.ravel()]
            out.append(array("char", f"{name}_{code}_{part}", runs((mask.shape[1], height, shape))))
        glyphs.append(f"{{{advance}, {name}_{code}_body, {name}_{code}_edge}}")
    return "".join(out) + f"static const font_t {name} = {{{height}, {baseline}, {{" + ", ".join(glyphs) + "}};\n"


def icons():
    """The title's icons as runs, as letters are: a grid, a cup and sliders."""
    def grid(draw):
        for x in (1, 8, 15):
            for y in (1, 8, 15):
                draw.rectangle((x, y, x + 4, y + 4), 1)

    def cup(draw):
        draw.rectangle((4, 0, 16, 9), 1)
        draw.polygon([(4, 9), (16, 9), (12, 14), (8, 14)], 1)
        draw.rectangle((9, 14, 11, 17), 1)
        draw.rectangle((4, 18, 16, 20), 1)
        draw.arc((0, 1, 8, 9), 90, 270, 1, 2)
        draw.arc((12, 1, 20, 9), 270, 90, 1, 2)

    def sliders(draw):
        for y, knob in ((3, 14), (10, 5), (17, 12)):
            draw.rectangle((0, y - 1, 20, y + 1), 1)
            draw.ellipse((knob - 3, y - 3, knob + 3, y + 3), 1)

    out = f"enum {{ ICON = {ICON} }};\n"
    for name, shape in (("levels", grid), ("scores", cup), ("options", sliders)):
        image = Image.new("1", (ICON, ICON))
        shape(ImageDraw.Draw(image))
        out += array("char", f"icon_{name}", runs((ICON, ICON, [1 if shown else None for shown in np.array(image).ravel()])))
    return out


def opus(wav):
    with tempfile.TemporaryDirectory() as tmp:
        source, clip = Path(tmp) / "sound.wav", Path(tmp) / "sound.opus"
        source.write_bytes(wav)
        subprocess.run(["ffmpeg", "-v", "error", "-i", source, "-ac", "1", "-ar", str(RATE), "-map_metadata", "-1", "-fflags", "+bitexact",
                        "-flags:a", "+bitexact", "-c:a", "libopus", "-application", "lowdelay", "-b:a", BITRATE, clip], check=True)
        return clip.read_bytes()


def array(kind, name, values, length=""):
    rows = [",".join(map(str, values[i:i + 32])) for i in range(0, len(values), 32)]
    return f"static const unsigned {kind} {name}[{length}] = {{\n" + ",\n".join(rows) + "};\n"


def objects(level):
    """How many objects a level has: after its name, the ball's place and its size."""
    return struct.unpack_from("<H", level, 10 + 2 * level[9] + 9 + 9)[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("sis", type=Path)
    parser.add_argument("--original", type=Path, help="write the original's program there too, for compare.c")
    parser.add_argument("--perf", action="store_true", help="the app logs how long each part of a frame takes (>app.logs)")
    parser.add_argument("app", type=Path, help="the folder to make the app's source in, named after its ID")
    options = parser.parse_args()
    files = unpack(options.sis.read_bytes())
    missing = [name for name in ("bounce.mbm", "obstacle.mbm", "brick1.mbm", "level.021") if name not in files]
    if missing:
        sys.exit(f"{options.sis.name} isn't Bounce for Series 60: it lacks {', '.join(missing)}.")

    if options.original:
        options.original.write_bytes(files["bounce.app"])

    images = []
    for name, file, number, mask, ways in PICTURES:
        image = picture(files, file, number, mask)
        images += [(name, turn(image, 2))] if ways < 0 else [(f"{name}_WAY_{way}" if way else name, turn(image, way)) for way in range(ways)]
    for name, small, big in BALLS:
        small, big = picture(files, "bounce", *small), picture(files, "bounce", *big)
        images += [(f"{name}_{size}", small if size == SMALL else scale(big, size)) for size in range(SMALL, BIG + 1)]
    # How the bar looks where it shows how much of a power is left: the original turns its colors around.
    width, height, pixels = images[0][1]
    images.append(("BAR_INVERTED", (width, height, [p ^ WHITE for p in pixels])))
    images.append(("LOGO", cut_out(picture(files, *TITLE))))
    # Over a dimmed game the menu's own colors stay bright, so no picture shares them.
    bright = list(MENU_COLORS.values())
    colors, places = palette(images, COLORS - len(bright), (BLACK, SKY))
    places = {c: place + len(bright) for c, place in places.items()}
    colors = bright + colors
    dimmed = bright + [sum(int((c >> shift & 15) * DIMMED) << shift for shift in (8, 4, 0)) for c in colors[len(bright):]]
    levels = [files[f"level.{i + 1:03}"] for i in range(LEVELS)]

    out = [f"/* Made by {Path(__file__).relative_to(ROOT)} from the owner's copy. Not to be published. */\n",
           f"enum {{ LEVELS = {LEVELS}, MAX_OBJECTS = {max(map(objects, levels))} }};\n",
           "enum { " + ", ".join(f"PIC_{name}" for name, _ in images) + ", PICTURES };\n",
           f"enum {{ FONT_MARGIN = {FONT_MARGIN} }};\n",
           f"enum {{ BLACK = {places[BLACK]}, SKY = {places[SKY]}, COLORS = {COLORS} }};\n",
           "enum { " + ", ".join(MENU_COLORS) + " };\n",
           "typedef struct { short w, h; const unsigned char *pixels, *runs; } picture_t;\n",
           "typedef struct { unsigned char advance; const unsigned char *body, *edge; } glyph_t;\n",
           f"typedef struct {{ short height, baseline; glyph_t glyphs[{ord('z') - ord(' ') + 1}]; }} font_t;\n",
           array("short", "colors", [rgb565(c) for c in colors], COLORS), array("short", "dimmed_colors", [rgb565(c) for c in dimmed], COLORS)]
    out += [font(name, size) for name, size in FONT_SIZES.items()] + [icons()]
    rows = []
    for i, (_, image) in enumerate(images):
        clear = None in image[2]
        out.append(array("char", f"pixels_{i}", [places[p] for p in image[2] if p is not None]))
        if clear:
            out.append(array("char", f"runs_{i}", runs(image)))
        rows.append(f"{{{image[0]}, {image[1]}, pixels_{i}, {f'runs_{i}' if clear else 0}}}")
    out.append("static const picture_t pictures[PICTURES] = {" + ", ".join(rows) + "};\n")
    out += [array("char", f"level_{i}", level) for i, level in enumerate(levels)]
    out.append("static const unsigned char *const levels[LEVELS] = {" + ", ".join(f"level_{i}" for i in range(LEVELS)) + "};\n")

    clips = [opus(files[f"{name.lower()}.wav"]) for name in SOUNDS]
    out += [array("char", f"sound_{i}", clip) for i, clip in enumerate(clips)]
    out.append("static const struct { const unsigned char *data; int size; } sounds[] = {" +
               ", ".join(f"{{sound_{i}, sizeof sound_{i}}}" for i in range(len(clips))) + "};\n")
    print(f"Pictures {sum(len(image[2]) for _, image in images)} B, levels {sum(map(len, levels))} B, sounds {sum(map(len, clips))} B")

    options.app.mkdir(parents=True, exist_ok=True)
    data = options.app / "data.h"
    data.write_text("".join(out))
    (options.app / f"{options.app.name}.c").write_text(
        "#define BOUNCE_PERF\n" * options.perf + f'#define BOUNCE_DATA "{data.resolve()}"\n#include "{ROOT / "apps/bounce/bounce.c"}"\n')


if __name__ == "__main__":
    main()
