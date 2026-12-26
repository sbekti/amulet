import contextlib
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import flash
from flash import NEW, OTADATA, SECTOR, SLOTS, VALID, entry

EMPTY = b"\xff" * SECTOR


class SlotsTest(unittest.TestCase):
    def run_flash(self, command, *args, otadata, fails_at=None):
        """Runs COMMAND on a board with OTADATA, whose write number FAILS_AT fails. Returns the slots written, and
        otadata after each erase and each write."""
        states, slots, resets = [otadata], [], []

        def esptool(after, reset, tool, address=None, name=None):
            if tool == "read-mac":
                resets.append(reset)
                return
            if len(states) // 2 + len(slots) == fails_at:
                raise OSError("USB disconnected")
            address = int(address, 16)
            if address in SLOTS.values():
                slots.append(address)
                return
            at = address - OTADATA
            for sector in (EMPTY, Path(name).read_bytes()):
                states.append(states[-1][:at] + sector + states[-1][at + SECTOR:])

        with tempfile.TemporaryDirectory() as tmp, contextlib.chdir(tmp), patch.object(flash, "esptool", esptool), \
                patch.object(flash, "booted", return_value="1.0.0"):
            Path("app.bin").write_bytes(bytes(48) + b"1.0.0".ljust(32, b"\0"))
            if fails_at is None:
                self.assertTrue(command(*args))
            else:
                self.assertRaises(OSError, command, *args)
        self.assertEqual(resets, ["watchdog-reset"])   # never left in the loader
        return slots, states

    def test_installs_into_the_other_slot_as_a_trial(self):
        for stable, dev, seq in (("ota_0", "ota_1", 1), ("ota_1", "ota_0", 2)):
            for before in (2 * EMPTY, entry(7, VALID) + entry(8, VALID), entry(8, VALID) + entry(7, VALID)):
                slots, states = self.run_flash(flash.install, "app.bin", stable, otadata=before)
                self.assertEqual(slots, [SLOTS[dev]])
                self.assertEqual(states[-1], entry(seq, VALID) + entry(seq + 1, NEW))

    def test_a_failed_write_leaves_the_stable_version_selected(self):
        _, states = self.run_flash(flash.install, "app.bin", "ota_1", otadata=entry(7, VALID) + entry(8, VALID), fails_at=2)
        self.assertEqual(states[-1], 2 * entry(2, VALID))

    def test_the_stable_entry_is_there_whenever_the_power_goes(self):
        stable = entry(2, VALID)
        for before in (2 * stable, stable + entry(3, VALID)):
            for command, args in ((flash.back_to_stable, ("ota_1",)), (flash.install, ("app.bin", "ota_1"))):
                _, states = self.run_flash(command, *args, otadata=before)
                self.assertTrue(all(stable in (state[:SECTOR], state[SECTOR:]) for state in states))


if __name__ == "__main__":
    unittest.main()
