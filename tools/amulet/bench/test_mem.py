"""Task snapshots can lose rows even when the final count arrives."""
import re
import unittest
from unittest.mock import patch

import mem


class MemoryTest(unittest.TestCase):
    @patch("mem.Link")
    def test_retry_whole_snapshot(self, link):
        task = "@task Tmr Svc prio 1 free 1412 of 2048 internal B"
        partial = [task, "@tasks 2;"]
        heaps = [f"@heap {name} 100 50 80" for name in ("internal", "dma", "psram")]
        link.return_value.lines.side_effect = [partial, heaps + [task, task, "@tasks 2;"]]
        link.return_value.expect.return_value = re.search(
            mem.HEARTBEAT, "hb t=1s setup=yes wifi=up ws=up raw=up ble=off int=1K/1K min=1K dma=1K/1K psram=1K")
        report = mem.collect("wifi")
        link.assert_called_once_with("wifi")
        self.assertTrue(report["tasks_complete"])
        self.assertEqual(len(report["tasks"]), 2)
        self.assertEqual(report["heap_bytes"]["dma"]["minimum"], 50)
