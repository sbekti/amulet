import contextlib
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import flash
from flash import OTADATA, SECTOR, STATE_ABORTED, STATE_INVALID, STATE_VALID, crc, entries, next_otadata


def otadata(*slots):
    """Otadata with (seq, state) in sector 0 and then sector 1; None leaves a sector erased."""
    out = bytearray(b"\xff" * 2 * SECTOR)
    for sector, entry in enumerate(slots):
        if entry:
            seq, state = entry
            struct.pack_into("<I20sII", out, sector * SECTOR, seq, b"\xff" * 20, state, crc(seq))
    return bytes(out)


def selected(data):
    seq, sector, state = max(entries(data))
    return (seq - 1) % 2, sector, state


def install(data):
    address, block, target = next_otadata(data)
    assert len(block) == SECTOR
    offset = address - OTADATA
    return data[:offset] + block + data[offset + SECTOR:], target


class NextOtadataTest(unittest.TestCase):
    def test_failed_app_write_leaves_boot_selection_alone(self):
        writes, resets = [], []

        def run(after, reset, command, address=None, *args):
            resets.append((reset, command))
            if command == "read-mac":
                return
            if command == "read-flash":
                Path(args[-1]).write_bytes(otadata((1, STATE_VALID), (2, STATE_ABORTED)))
                return
            writes.append(int(address, 16))
            raise OSError("USB disconnected")

        with tempfile.TemporaryDirectory() as tmp, contextlib.chdir(tmp), patch.object(flash, "esptool", run):
            with self.assertRaisesRegex(OSError, "USB disconnected"):
                flash.install("app.bin")
        self.assertEqual(writes, [flash.SLOTS[1]])
        self.assertEqual(resets[-1], ("watchdog-reset", "read-mac"))   # not left in the loader

    def test_erased_otadata_installs_to_ota_1(self):
        data, slot = install(otadata())
        self.assertEqual(slot, 1)
        self.assertEqual(selected(data), (1, 0, STATE_VALID))

    def test_running_ota_1_installs_to_ota_0_in_the_other_sector(self):
        data, slot = install(otadata((3, 2), (4, 2)))
        self.assertEqual(slot, 0)
        self.assertEqual(selected(data), (0, 0, STATE_VALID))
        self.assertEqual(data[SECTOR:], otadata((3, 2), (4, 2))[SECTOR:])

    def test_rolled_back_entry_counts_as_not_running(self):
        for state in (STATE_ABORTED, STATE_INVALID):
            old = otadata((1, STATE_VALID), (2, state))
            data, slot = install(old)
            self.assertEqual(slot, 1)
            self.assertEqual(selected(data), (1, 1, STATE_VALID))
            self.assertEqual(data[:SECTOR], old[:SECTOR])
            self.assertGreater(max(entries(data))[0], 2)

    def test_pending_trial_is_left_alone(self):
        for state in (0, 1):
            with self.assertRaises(ValueError):
                next_otadata(otadata((1, STATE_VALID), (2, state)))

    def test_corrupt_entry_is_ignored(self):
        broken = bytearray(otadata((5, 2), (6, 2)))
        broken[SECTOR + 28] ^= 1
        data, slot = install(bytes(broken))
        self.assertEqual(slot, 1)
        self.assertEqual(selected(data), (1, 1, STATE_VALID))


if __name__ == "__main__":
    unittest.main()
