import struct
import unittest

from flash import SECTOR, STATE_ABORTED, STATE_UNDEFINED, crc, entries, next_otadata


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


class NextOtadataTest(unittest.TestCase):
    def test_erased_otadata_installs_to_ota_1(self):
        data, slot = next_otadata(otadata())
        self.assertEqual(slot, 1)
        self.assertEqual(selected(data), (1, 0, STATE_UNDEFINED))

    def test_running_ota_1_installs_to_ota_0_in_the_other_sector(self):
        data, slot = next_otadata(otadata((3, 2), (4, 2)))
        self.assertEqual(slot, 0)
        self.assertEqual(selected(data), (0, 0, STATE_UNDEFINED))
        self.assertEqual(data[SECTOR:], otadata((3, 2), (4, 2))[SECTOR:])

    def test_rolled_back_entry_counts_as_not_running(self):
        data, slot = next_otadata(otadata((1, 2), (2, STATE_ABORTED)))
        self.assertEqual(slot, 1)
        self.assertEqual(selected(data)[:2], (1, 0))
        self.assertGreater(max(entries(data))[0], 2)

    def test_corrupt_entry_is_ignored(self):
        broken = bytearray(otadata((5, 2), (6, 2)))
        broken[SECTOR + 28] ^= 1
        data, slot = next_otadata(bytes(broken))
        self.assertEqual(slot, 1)
        self.assertEqual(selected(data), (1, 1, STATE_UNDEFINED))


if __name__ == "__main__":
    unittest.main()
