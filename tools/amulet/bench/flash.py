"""Installs firmware on the board over USB, goes back to its stable version, or reads all of its flash (amulet flash,
stable, backup).

  flash.py install IMAGE STABLE   into the slot that isn't STABLE (ota_0 or ota_1), as a trial
  flash.py stable STABLE
  flash.py backup OUT

It runs on the bench host in a temporary folder, with pipe.py and Espressif's standalone esptool beside it: standard
library only.
"""
import binascii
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
SLOTS = {"ota_0": 0x20000, "ota_1": 0x420000}
NEW, VALID = 0, 2   # esp_ota_img_states_t
BOOT_S = 75   # a trial confirms itself after 30 s


def entry(seq, state):
    """A sector of otadata: esp_ota_select_entry_t is seq, label[20], state, crc. The bootloader runs the highest seq,
    in slot (seq - 1) % 2."""
    crc = binascii.crc32(struct.pack("<I", seq), 0xFFFFFFFF)
    return struct.pack("<I20sII", seq, b"\xff" * 20, state, crc).ljust(SECTOR, b"\xff")


def esptool(*args, **env):
    subprocess.run(["./esptool", "--chip", "esp32s3", "-p", find_board(), *args], check=True, stdout=sys.stderr,
                   env=os.environ | env)


def boot_from(stable):
    """Both sectors of otadata name STABLE, one after the other: the power can go at any moment. A trial replaces the
    second, so the first is STABLE's from the first time on."""
    Path("stable.bin").write_bytes(entry(list(SLOTS).index(stable) + 1, VALID))
    esptool("--after", "no-reset", "write-flash", hex(OTADATA + SECTOR), "stable.bin")
    esptool("--after", "no-reset", "write-flash", hex(OTADATA), "stable.bin")


def leave_loader():
    esptool("--after", "watchdog-reset", "read-mac")


def install(image, stable):
    """STABLE is selected while the other slot is written. That one then boots as a trial: unless its firmware confirms
    itself, the bootloader goes back to STABLE at the next restart."""
    dev = next(slot for slot in SLOTS if slot != stable)
    Path("trial.bin").write_bytes(entry(list(SLOTS).index(stable) + 2, NEW))
    try:
        boot_from(stable)
        esptool("--after", "no-reset", "write-flash", hex(SLOTS[dev]), image)
        esptool("--after", "no-reset", "write-flash", hex(OTADATA + SECTOR), "trial.bin")
    finally:
        leave_loader()
    version = Path(image).read_bytes()[48:80].rstrip(b"\0").decode()   # esp_app_desc_t after the image header
    print(f"Installed {version} to {dev}", flush=True)
    running = booted(version)
    if running and running != version:
        print(f"{version} failed its trial. The charm went back to {stable}.", file=sys.stderr)
    return running == version


def back_to_stable(stable):
    try:
        boot_from(stable)
    finally:
        leave_loader()
    return booted() is not None


def backup(out):
    """Left booted: on the S3's USB Serial/JTAG a hard reset stays in the ROM loader, a watchdog reset boots. esptool
    5.3.1's default stub stalls reading some sectors there (this board's factory image at 0x596000, every time), and
    its legacy stub reads them."""
    esptool("-b", "921600", "--after", "watchdog-reset", "read-flash", "0", "ALL", out, ESPTOOL_STUB_VERSION="1")
    return True


def booted(trial=None):
    """The version that runs after the reset, as ESP-IDF's app_init names it in the log. If that's TRIAL, only once it
    has confirmed itself."""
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
        log += data
        versions = re.findall(rb"App version: +(\S+)\s", log)   # early in the log, which USB can miss after a reset
        confirmed = trial and b"confirmed: this image stays" in log
        if confirmed or (versions and versions[-1].decode() != trial):
            version = trial if confirmed else versions[-1].decode()
            print("Running", version, flush=True)
            return version
    print(f"The board didn't {'confirm' if trial else 'report'} a version within {BOOT_S} s", file=sys.stderr)
    return None


if __name__ == "__main__":
    try:
        sys.exit(not {"install": install, "stable": back_to_stable, "backup": backup}[sys.argv[1]](*sys.argv[2:]))
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
