"""Task snapshots can lose rows even when the final count arrives."""
from copy import deepcopy
import re
import unittest
from unittest.mock import patch

import mem


class MemoryTest(unittest.TestCase):
    @patch("mem.Link")
    def test_retry_whole_snapshot(self, link):
        task = "@task Tmr Svc prio 1 free 1412 of 2048 internal B"
        partial = [task, "@tasks 2;"]
        link.return_value.ask.return_value = dict(version="test", sha="abc", usb=True, asleep=True, trial=False)
        heaps = [f"@heap {name} 100 50 80" for name in ("internal", "dma", "psram")]
        link.return_value.lines.side_effect = [partial, heaps + [task, task, "@tasks 2;"]]
        link.return_value.expect.return_value = re.search(
            mem.HEARTBEAT, "hb t=1s setup=yes wifi=up ws=up raw=up ble=off int=1K/1K min=1K dma=1K/1K psram=1K")
        report = mem.collect("wifi")
        link.assert_called_once_with("wifi")
        self.assertTrue(report["tasks_complete"])
        self.assertEqual(len(report["tasks"]), 2)
        self.assertEqual(report["heap_bytes"]["dma"]["minimum"], 50)
        self.assertEqual(report["device"]["sha"], "abc")

    def test_compare_snapshots(self):
        before = dict(transport="wifi", device=dict(usb=True, asleep=True, trial=False, sha="first"),
                      wifi="up", ws="up", raw="up", ble="off", tasks_complete=True,
                      task_count=1, tasks=[{"name": "main"}],
                      heap_bytes={p: dict(free=110, minimum=50, largest=80) for p in mem.POOLS})
        after = deepcopy(before)
        after["device"]["sha"] = "second"
        after["heap_bytes"]["internal"].update(free=100, largest=90)
        delta = mem.compare(before, after)
        self.assertEqual(delta["internal"], dict(free=-10, minimum=0, largest=10))
        self.assertEqual(delta["psram"]["free"], 0)
        after["device"]["asleep"] = False
        with self.assertRaisesRegex(ValueError, "asleep"):
            mem.compare(before, after)
        after["tasks_complete"] = False
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            mem.compare(before, after)
