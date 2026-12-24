"""Installs firmware on the board over USB, or reads all of its flash (amulet flash, amulet backup).

  flash.py install IMAGE   into the slot the charm isn't running
  flash.py backup OUT

It runs on the bench host in a temporary folder, with pipe.py and Espressif's standalone esptool beside it: standard
library only. The new app is written and verified before it is selected, as VALID, in the other otadata sector. Only
Wi-Fi updates run a trial and record the previous image in NVS.
"""
import binascii
import contextlib
import os
import re
import select
import struct
import subprocess
import sys
import time
from pathlib import Path

from pipe import find_board, open_board

OTADATA, SECTOR = 0x1D000, 0x1000                  # partitions_muse.csv
SLOTS = {0: 0x20000, 1: 0x420000}                   # ota_0, ota_1
STATE_VALID, STATE_INVALID, STATE_ABORTED = 2, 3, 4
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


def esptool(*args, **env):
    subprocess.run(["./esptool", "--chip", "esp32s3", "-p", find_board(), *args], check=True, stdout=sys.stderr,
                   env=os.environ | env)


def install(image):
    try:
        esptool("--after", "no-reset", "read-flash", hex(OTADATA), hex(2 * SECTOR), "otadata.bin")
        address, otadata, slot = next_otadata(Path("otadata.bin").read_bytes())
        Path("next.bin").write_bytes(otadata)
        esptool("--after", "no-reset", "write-flash", hex(SLOTS[slot]), image)
        esptool("--after", "watchdog-reset", "write-flash", hex(address), "next.bin")
    except (OSError, ValueError, subprocess.CalledProcessError):
        with contextlib.suppress(OSError, subprocess.CalledProcessError):
            esptool("--after", "watchdog-reset", "read-mac")   # out of the loader, to the version that ran
        raise
    version = Path(image).read_bytes()[48:80].rstrip(b"\0").decode()   # esp_app_desc_t after the image header
    print(f"Installed {version} to ota_{slot}", flush=True)
    return booted(version)


def backup(out):
    """Left booted: on the S3's USB Serial/JTAG a hard reset stays in the ROM loader, a watchdog reset boots. esptool
    5.3.1's default stub stalls reading some sectors there (this board's factory image at 0x596000, every time), and
    its legacy stub reads them."""
    esptool("-b", "921600", "--after", "watchdog-reset", "read-flash", "0", "ALL", out, ESPTOOL_STUB_VERSION="1")
    return True


def booted(version):
    """Reads the log through the reset until ESP-IDF's app_init names the running version."""
    end, log, board = time.monotonic() + BOOT_S, b"", None
    while (left := end - time.monotonic()) > 0:
        board = open_board() if board is None else board
        if board is None:
            time.sleep(0.05)
            continue
        try:
            data = os.read(board, 4096) if select.select([board], [], [], left)[0] else b""
        except OSError:
            data = b""
        if not data:   # the reset takes it off USB
            os.close(board)
            board = None
        log = (log + data)[-8192:]
        if running := re.search(rb"App version: +(\S+)\s", log):
            print("Running", running.group(1).decode())
            return running.group(1).decode() == version
    print(f"The board didn't report a version within {BOOT_S} s", file=sys.stderr)
    return False


if __name__ == "__main__":
    try:
        sys.exit(not {"install": install, "backup": backup}[sys.argv[1]](sys.argv[2]))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
