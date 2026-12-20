#!/usr/bin/env python3
"""Install a signed app over USB into the slot the charm isn't running (amulet flash).

  flash.py PORT IMAGE

Write and verify the inactive app before selecting it as VALID in the other otadata sector.
Only Wi-Fi updates run a trial and record the previous image in NVS.
"""
import binascii
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from benchd import open_port

OTADATA, SECTOR = 0x1D000, 0x1000                  # partitions_muse.csv
SLOTS = {0: 0x20000, 1: 0x420000}                   # ota_0, ota_1
STATE_VALID, STATE_INVALID, STATE_ABORTED = 2, 3, 4
CACHE = Path.home() / ".cache/amulet"
BOOT_S = 30


def crc(seq):
    return binascii.crc32(struct.pack("<I", seq), 0xFFFFFFFF)


def entries(otadata):
    """(seq, sector, state) of each otadata entry with a valid CRC: esp_ota_select_entry_t is seq, label[20], state,
    crc."""
    for sector in (0, 1):
        seq, _, state, stored = struct.unpack_from("<I20sII", otadata, sector * SECTOR)
        if seq != 0xFFFFFFFF and stored == crc(seq):
            yield seq, sector, state


def next_otadata(otadata):
    """The otadata that boots the slot not running now, and that slot. The bootloader runs the newest entry that
    wasn't rolled back (INVALID or ABORTED), or ota_0 when there is none."""
    valid = sorted(entries(otadata))
    usable = [entry for entry in valid if entry[2] not in (STATE_INVALID, STATE_ABORTED)]
    if usable and usable[-1][2] in (0, 1):
        raise ValueError("Finish the pending firmware trial before flashing")
    active, sector, _ = usable[-1] if usable else (1, 1, STATE_VALID)
    running = (active - 1) % 2
    target = 1 - running
    newest = valid[-1][0] if valid else 0
    seq = newest + 1 if newest % 2 == target else newest + 2   # slot = (seq - 1) % 2
    entry = struct.pack("<I20sII", seq, b"\xff" * 20, STATE_VALID, crc(seq))
    return OTADATA + (1 - sector) * SECTOR, entry.ljust(SECTOR, b"\xff"), target


def esptool(port, *args):
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, *args], check=True)


def main():
    port, image = sys.argv[1], Path(sys.argv[2])
    with tempfile.TemporaryDirectory() as tmp:
        current = Path(tmp) / "otadata.bin"
        esptool(port, "--after", "no-reset", "read-flash", hex(OTADATA), hex(2 * SECTOR), str(current))
        address, otadata, slot = next_otadata(current.read_bytes())
        Path(tmp, "next.bin").write_bytes(otadata)
        previous = CACHE / f"ota_{slot}.bin"
        diff = ["--diff-with", str(previous)] if previous.exists() else []
        esptool(port, "--after", "no-reset", "write-flash", hex(SLOTS[slot]), str(image), *diff)
        esptool(port, "--after", "watchdog-reset", "write-flash", hex(address), str(Path(tmp, "next.bin")))
    CACHE.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(image, previous)
    version = image.read_bytes()[48:80].rstrip(b"\0").decode()   # esp_app_desc_t after the image header
    print(f"Installed {version} to ota_{slot}", flush=True)
    return 0 if booted(port, version) else 1


def booted(link, version):
    """Reads the log through the reset until ESP-IDF's app_init names the running version."""
    end, buf, board = time.monotonic() + BOOT_S, b"", None
    while time.monotonic() < end:
        board = board or open_port(link)
        try:
            buf = (buf + (board.read(4096) if board else b""))[-8192:]
        except OSError:
            board = None
        running = re.search(rb"App version: +(\S+)", buf)
        if running:
            print("Running", running.group(1).decode())
            return running.group(1).decode() == version
        time.sleep(0.05)
    print(f"The board didn't report a version within {BOOT_S} s", file=sys.stderr)
    return False


if __name__ == "__main__":
    sys.exit(main())
