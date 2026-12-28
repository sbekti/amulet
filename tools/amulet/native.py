"""Links and packs signed native modules for the charm (esp32/components/muse_apps/include/muse_native_api.h).

A module is linked twice, at two addresses. The words that differ are the ones that hold an address, and the loader
moves them. SPDX-License-Identifier: Apache-2.0
"""
import json
import os
from pathlib import Path
import struct
import subprocess

TOOL = "xtensa-esp32s3-elf-"
FLAGS = ["-mlongcalls", "-mtext-section-literals", "-ffunction-sections", "-fdata-sections"]
SCRIPT = Path(__file__).with_name("native.ld")


def link_at(objects, base, elf):
    rom = Path(os.environ["IDF_PATH"]) / "components/esp_rom/esp32s3/ld"
    subprocess.run([TOOL + "gcc", "-nostdlib", "-nostartfiles", "-Wl,--gc-sections", "-Wl,--no-check-sections",
                    f"-Wl,--defsym=LINK_BASE={base}", "-T", SCRIPT, *objects, "-lgcc",
                    *(x for name in ("", ".libgcc", ".libc", ".newlib") for x in ("-T", rom / f"esp32s3.rom{name}.ld")),
                    "-o", elf], check=True)
    parts = []
    for section in (".text", ".rodata", ".data"):
        part = elf.with_suffix(".part")
        subprocess.run([TOOL + "objcopy", "-O", "binary", "-j", section, elf, part], check=True)
        parts.append(part.read_bytes())
        part.unlink()
    return b"".join(parts)


def link(objects, out, magic, api, data_bytes=0, data_sha256=""):
    """Writes the module OUT, whose entry is module_main. Its ELF files stay beside it."""
    first, second = 0x100000, 0x300000
    elf = out.with_name(f"{out.stem}-{first:x}.elf")
    a, b = link_at(objects, first, elf), link_at(objects, second, out.with_name(f"{out.stem}-{second:x}.elf"))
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
    header = struct.pack("<8I68s", magic, api, len(a), zero, entry, len(relocs), first, data_bytes, data_sha256.encode())
    out.write_bytes(header + a + struct.pack(f"<{len(relocs)}I", *relocs))
    print(f"{out.name}: {out.stat().st_size} bytes: image {len(a)}, zeroed {zero}, {len(relocs)} addresses")


def leb(n):
    out = bytearray()
    while n > 0x7F:
        out.append(n & 0x7F | 0x80)
        n >>= 7
    return bytes([*out, n])


def pack(signed, manifest, out, section_name="gadget.native"):
    """A WebAssembly module without code: the App Store and the charm take it as any app."""
    def section(name, content):
        body = leb(len(name)) + name.encode() + content
        return b"\0" + leb(len(body)) + body

    out.write_bytes(b"\0asm\1\0\0\0" + section("gadget.manifest", json.dumps(manifest).encode())
                    + section(section_name, signed.read_bytes()))
    print(f"{out.name}: {out.stat().st_size} bytes")
