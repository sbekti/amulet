#!/usr/bin/env python3
"""Build Doom as a native app of the charm (muse_native_api.h): `amulet doom` runs this, then signs and packs it.

  build.py link                 the module, build-charm/doom.mod, inside the ESP-IDF environment
  build.py pack SIGNED [DATA]   the app for the App Store, doom.wasm, from the signed module, and its data

tools/amulet/native.py links and packs it. SPDX-License-Identifier: GPL-3.0-or-later
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/amulet"))
import native  # noqa: E402

HERE = Path(__file__).resolve().parent
DOOM = HERE.parent
API = DOOM.parents[1] / "esp32/components/muse_apps/include"
BUILD = DOOM / "build-charm"
SPEED = {"pd_render.cpp", "slot_render.cpp", "emu8950.c", "video.c", "module.c", "r_segs.c", "r_bsp.c", "r_main.c",
         "r_plane.c", "r_things.c", "tiny_huff.c", "image_decoder.c", "m_fixed.c"}
FLAGS = [*native.FLAGS, "-fms-extensions", "-w",
         "-DNDEBUG", "-DDOOM_TWO_CORES=1", f"-I{API}", *(f"-I{DOOM / d}" for d in (
             "port", "engine/src", "engine/src/pico", "engine/src/doom", "engine/opl")),
         f"@{DOOM / 'defines.txt'}", "-include", "pico.h"]
MANIFEST = {"api": "1.12", "name": "doom", "title": "Doom", "icon": "marine", "color": "maroon",
            "description": "Shareware Doom: Knee-Deep in the Dead."}
# doom1.whx, id Software's shareware DOOM1.WAD 1.9 as rp2040-doom converts it.
DATA_BYTES, DATA_SHA256 = 1800344, "87ea79020578fa2e72fc204f67ff2ce45bd73a266a369670da7a019028b0d893"
# Kept out: the DeHackEd parsers, which the defines already leave empty.
SOURCES = sorted(p for d in ("engine/src", "engine/src/doom", "engine/opl", "port", "charm") for p in (DOOM / d).iterdir()
                 if p.suffix in (".c", ".cpp") and not p.name.startswith("deh_") or p.name == "deh_str.c")


def compile(source):
    out = BUILD / (source.name + ".o")
    cpp = source.suffix == ".cpp"
    newest = max(source.stat().st_mtime, (DOOM / "defines.txt").stat().st_mtime, Path(__file__).stat().st_mtime,
                 *(h.stat().st_mtime for d in (DOOM / "port", DOOM / "engine/src", DOOM / "engine/opl", HERE, API) for h in d.rglob("*.h")))
    if not out.exists() or out.stat().st_mtime < newest:
        subprocess.run([native.TOOL + ("g++" if cpp else "gcc"), "-O2" if source.name in SPEED else "-Os",
                        *(("-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics") if cpp
                          else ("-std=gnu11", "-fcommon")), *FLAGS, "-c", source, "-o", out], check=True)
    return out


def build():
    BUILD.mkdir(exist_ok=True)
    with ThreadPoolExecutor(3) as pool:
        objects = list(pool.map(compile, SOURCES))
    native.link(objects, BUILD / "doom.mod", 0x54414E4D, 1, DATA_BYTES, DATA_SHA256)


def pack(signed, data=None):
    BUILD.mkdir(exist_ok=True)
    if data:
        content = data.read_bytes()
        assert hashlib.sha256(content).hexdigest() == DATA_SHA256, "Not the doom1.whx that this Doom reads"
        (BUILD / f"{DATA_SHA256}.data").write_bytes(content)
    native.pack(signed, MANIFEST, BUILD / "doom.wasm")


if __name__ == "__main__":
    if sys.argv[1] == "link":
        build()
    else:
        pack(*map(Path, sys.argv[2:]))
