#!/usr/bin/env python3
"""Build avatars as packages for the charm (muse_character.h): `amulet avatar` runs this, then signs and packs them.

  build.py link SOURCES OUT     SOURCES/NAME.c, each a renderer as in muse_pixel.h, to OUT/NAME.mod, inside the ESP-IDF environment
  build.py pack OUT             OUT/avatar-NAME.wasm, which has its ID for a name, from each signed OUT/NAME.signed

SPDX-License-Identifier: Apache-2.0
"""
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import native  # noqa: E402

MUSE = HERE.parents[2] / "esp32/components/muse"


def link(sources, out):
    interface = (MUSE / "muse_character.h").read_text()
    magic, api = (int(re.search(rf"#define MUSE_CHARACTER_{name} (\w+?)u?\b", interface)[1], 0) for name in ("MAGIC", "API"))
    out.mkdir(parents=True, exist_ok=True)
    for old in out.iterdir():
        old.unlink()
    names = sorted(p.stem for p in sources.glob("*.c"))
    assert names, f"No avatars in {sources}"
    for name in names:
        objects = []
        for source in (sources / f"{name}.c", HERE / "module.c"):
            objects.append(out / f"{name}-{source.stem}.o")
            subprocess.run([native.TOOL + "gcc", "-std=gnu17", "-Os", "-Wall", "-Werror", *native.FLAGS, f"-I{MUSE}",
                            "-c", source, "-o", objects[-1]], check=True)
        native.link(objects, out / f"{name}.mod", magic, api)


def pack(out):
    for signed in sorted(out.glob("*.signed")):
        name = signed.stem
        native.pack(signed, {"type": "avatar", "name": f"avatar-{name}", "title": name.capitalize()},
                    out / f"avatar-{name}.wasm", "gadget.avatar")   # no app has such a name


if __name__ == "__main__":
    {"link": link, "pack": pack}[sys.argv[1]](*map(Path, sys.argv[2:]))
