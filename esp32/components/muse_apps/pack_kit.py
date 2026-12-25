"""Packs the app kit (what app.api serves) for muse_apps_kit.c: pack_kit.py OUT FILE...

OUT holds the size of the unpacked text (4 bytes, little-endian), then a zlib stream of the files, each with a NUL after it."""
from pathlib import Path
import sys
import zlib


def pack(files):
    text = b"".join(Path(name).read_bytes() + b"\0" for name in files)
    return len(text).to_bytes(4, "little") + zlib.compress(text, 9)


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(pack(sys.argv[2:]))
