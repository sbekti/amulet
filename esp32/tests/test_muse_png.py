"""The PNG writer (muse_png.c): what Python reads back is the picture, pixel for pixel."""
import os
import random
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from array import array
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"


def rgb(color):
    r, g, b = color >> 11, color >> 5 & 63, color & 31
    return bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))


def read_png(data):
    """The rows as RGB. Every chunk's checksum must be right."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    chunks, at = [], 8
    while at < len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        body = data[at + 8:at + 8 + size]
        assert struct.unpack_from(">I", data, at + 8 + size)[0] == zlib.crc32(kind + body), kind
        chunks.append((kind, body))
        at += 12 + size
    kinds = [kind for kind, _ in chunks]
    assert kinds[0] == b"IHDR" and kinds[-1] == b"IEND" and set(kinds[1:-1]) == {b"IDAT"}
    width, height, *kind = struct.unpack(">IIBBBBB", chunks[0][1])
    assert kind == [8, 2, 0, 0, 0]   # 8 bits, RGB
    raw = zlib.decompress(b"".join(body for _, body in chunks[1:-1]))
    size = 1 + 3 * width
    assert len(raw) == size * height
    rows = [raw[y * size:(y + 1) * size] for y in range(height)]
    assert all(row[0] == 0 for row in rows)
    return [row[1:] for row in rows]


class PngTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.binary = Path(tmp.name) / "png"
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        *sanitizer_flags(), f"-I{ROOT / 'tests/png_fakes'}", f"-I{ROOT / 'tests/music_fakes'}", f"-I{MUSE}",
                        ROOT / "tests/png_harness.c", MUSE / "muse_png.c", "-o", cls.binary, "-lz"], check=True)

    def run_png(self, pixels, width, height, *more):
        return subprocess.run([self.binary, *map(str, (width, height, *more))], input=array("H", pixels).tobytes(),
                              capture_output=True, timeout=60)

    def check(self, pixels, width, height):
        run = self.run_png(pixels, width, height)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(read_png(run.stdout),
                         [b"".join(map(rgb, pixels[y * width:(y + 1) * width])) for y in range(height)])

    def test_every_color(self):
        self.check(range(1 << 16), 256, 256)

    def test_noise_as_large_as_the_screen(self):
        rng = random.Random(2)
        self.check([rng.randrange(1 << 16) for _ in range(480 * 480)], 480, 480)

    def test_writing_fails(self):
        pixels = [x * y & 0xFF for y in range(64) for x in range(64)]
        self.assertEqual(self.run_png(pixels, 64, 64, 1000).returncode, 0)
        for calls in range(12):
            with self.subTest(calls=calls):
                self.assertEqual(self.run_png(pixels, 64, 64, calls).returncode, 1)


if __name__ == "__main__":
    unittest.main()
