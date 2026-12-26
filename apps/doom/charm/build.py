#!/usr/bin/env python3
"""Build Doom as a native app of the charm (muse_native_api.h): `amulet doom` runs this, then signs and packs it.

  build.py link                 the module, build-charm/doom.mod, inside the ESP-IDF environment
  build.py pack SIGNED [DATA]   the app for the App Store, doom.wasm, from the signed module, and its data

The module is linked twice, at two addresses. The words that differ are the ones that hold an address, and the loader
moves them. SPDX-License-Identifier: GPL-3.0-or-later
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
DOOM = HERE.parent
NATIVE = DOOM.parents[1] / "esp32/components/muse_apps/include"
BUILD = DOOM / "build-charm"
TOOL = "xtensa-esp32s3-elf-"
SPEED = {"pd_render.cpp", "slot_render.cpp", "emu8950.c", "video.c", "module.c", "r_segs.c", "r_bsp.c", "r_main.c",
         "r_plane.c", "r_things.c", "tiny_huff.c", "image_decoder.c", "m_fixed.c"}
FLAGS = ["-mlongcalls", "-mtext-section-literals", "-ffunction-sections", "-fdata-sections", "-fms-extensions", "-w",
         "-DNDEBUG", "-DDOOM_TWO_CORES=1", f"-I{NATIVE}", *(f"-I{DOOM / d}" for d in (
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
                 *(h.stat().st_mtime for d in (DOOM / "port", DOOM / "engine/src", DOOM / "engine/opl", HERE, NATIVE) for h in d.rglob("*.h")))
    if not out.exists() or out.stat().st_mtime < newest:
        subprocess.run([TOOL + ("g++" if cpp else "gcc"), "-O2" if source.name in SPEED else "-Os",
                        *(("-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics") if cpp
                          else ("-std=gnu11", "-fcommon")), *FLAGS, "-c", source, "-o", out], check=True)
    return out


def link(objects, base):
    elf = BUILD / f"doom-{base:x}.elf"
    rom = Path(os.environ["IDF_PATH"]) / "components/esp_rom/esp32s3/ld"
    subprocess.run([TOOL + "gcc", "-nostdlib", "-nostartfiles", "-Wl,--gc-sections", "-Wl,--no-check-sections",
                    f"-Wl,--defsym=LINK_BASE={base}", "-T", HERE / "module.ld", *objects, "-lgcc",
                    *(x for name in ("", ".libgcc", ".libc", ".newlib") for x in ("-T", rom / f"esp32s3.rom{name}.ld")),
                    "-o", elf], check=True)
    parts = []
    for section in (".text", ".rodata", ".data"):
        part = BUILD / "part.bin"
        subprocess.run([TOOL + "objcopy", "-O", "binary", "-j", section, elf, part], check=True)
        parts.append(part.read_bytes())
    return elf, b"".join(parts)


def build():
    BUILD.mkdir(exist_ok=True)
    with ThreadPoolExecutor(3) as pool:
        objects = list(pool.map(compile, SOURCES))
    first, second = 0x100000, 0x300000
    elf, a = link(objects, first)
    _, b = link(objects, second)
    assert len(a) == len(b) and len(a) % 4 == 0, "The two links differ in size"
    move = second - first
    words = [struct.unpack(f"<{len(x) // 4}I", x) for x in (a, b)]
    relocs = [i * 4 for i, (x, y) in enumerate(zip(*words)) if x != y]
    assert all(words[1][at // 4] - words[0][at // 4] == move for at in relocs), "A difference that isn't an address"
    symbols = dict(reversed(line.split()[::2]) for line in subprocess.check_output([TOOL + "nm", elf], text=True).splitlines()
                   if len(line.split()) == 3)
    data = 0x3C000000 + first
    zero = int(symbols["zero_end"], 16) - int(symbols["image_end"], 16)
    assert int(symbols["image_end"], 16) - data == len(a), "The sections aren't contiguous"
    entry = int(symbols["module_main"], 16) - 0x42000000 - first
    header = struct.pack("<8I68s", 0x54414E4D, 1, len(a), zero, entry, len(relocs), first, DATA_BYTES, DATA_SHA256.encode())
    out = BUILD / "doom.mod"
    out.write_bytes(header + a + struct.pack(f"<{len(relocs)}I", *relocs))
    print(f"{out.name}: {out.stat().st_size} bytes: image {len(a)}, zeroed {zero}, {len(relocs)} addresses")


def leb(n):
    out = bytearray()
    while n > 0x7F:
        out.append(n & 0x7F | 0x80)
        n >>= 7
    return bytes([*out, n])


def pack(signed, data=None):
    """A WebAssembly module without code: the App Store and the charm take it as any app."""
    def section(name, content):
        body = leb(len(name)) + name.encode() + content
        return b"\0" + leb(len(body)) + body

    BUILD.mkdir(exist_ok=True)
    if data:
        content = data.read_bytes()
        assert hashlib.sha256(content).hexdigest() == DATA_SHA256, "Not the doom1.whx that this Doom reads"
        (BUILD / f"{DATA_SHA256}.data").write_bytes(content)
    out = BUILD / "doom.wasm"
    out.write_bytes(b"\0asm\1\0\0\0" + section("gadget.manifest", json.dumps(MANIFEST).encode())
                    + section("gadget.native", signed.read_bytes()))
    print(f"{out.name}: {out.stat().st_size} bytes")


if __name__ == "__main__":
    if sys.argv[1] == "link":
        build()
    else:
        pack(*map(Path, sys.argv[2:]))
