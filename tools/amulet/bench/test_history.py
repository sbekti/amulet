"""The usage history's totals, and a page that a log line cut into."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock

import history


def row(at_s, kind, value, text="", mv=4000, before=False):
    return dict(before=before, seq=0, at_s=at_s, kind=kind, value=value, mv=mv, text=text)


class HistoryTest(unittest.TestCase):
    def test_totals(self):
        s = history.summarize([
            row(0, "app", 1, "timer", before=True), row(0, "screen", 2, before=True),
            row(100, "power", 0), row(100, "battery", 90),
            row(160, "screen", 0, "auto-sleep"),
            row(200, "app", 0),
            row(400, "screen", 2, "lift"),
            row(3700, "battery", 80, mv=3900),
            row(4000, "power", 2, mv=3950),
            row(4100, "battery", 81),
        ], now_s=4200)
        self.assertEqual(s["times"]["screen", 2], 60 + 3800)   # from the oldest event on, not from the start
        self.assertEqual(s["times"]["screen", 0], 240)
        self.assertEqual(s["times"]["app", "timer"], 100)
        self.assertEqual(s["times"]["power", 0], 3900)
        self.assertEqual(s["wakes"], {"lift": 1})
        self.assertEqual(s["stretches"], [dict(done=True, start=dict(at_s=100, pct=90, mv=4000),
                                               end=dict(at_s=4000, pct=80, mv=3950))])

    def test_on_battery_before_the_oldest_event_and_still(self):
        s = history.summarize([row(5, "power", 0, before=True), row(6, "battery", 90, before=True),
                               row(100, "wifi", 0), row(3700, "battery", 85, mv=3950)], now_s=7300)
        self.assertEqual(s["stretches"], [dict(done=False, start=dict(at_s=100, pct=90, mv=4000),
                                               end=dict(at_s=7300, pct=85, mv=3950))])

    def test_reads_the_cards_file(self):
        text = """@event 0 6 boot 3 0
@event 1 20 screen 2 4000 start
@history {"boot":5,"before":0,"next":2,"first":0,"end":2,"holds":2730,"now_ds":600,"unix":1766500000}
@event 2 700 scr
@event 2 700 screen 0 4000 auto-sleep
@history {"boot":5,"before":0,"next":3,"first":0,"end":3,"holds":2730,"now_ds":900,"unix":1766500030}
@event 39 90 app 1 4000 music
@event 40 50 app 1 4000 timer
@event 40 50 app 1 4000 timer
@history {"boot":9,"before":0,"next":41,"first":0,"end":41,"holds":2730,"now_ds":60,"unix":60}
"""
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "amulet-history.txt"
            path.write_text(text)
            first, second = history.read_card(path)
        self.assertEqual([r["seq"] for r in first[0]], [0, 1, 2])
        self.assertEqual(first[1]["now_ds"], 900)
        self.assertEqual([r["text"] for r in second[0]], ["timer"])
        self.assertIn("auto-sleep", first[0][2]["text"])

    def test_asks_again_for_a_page_that_lost_a_line(self):
        link = Mock()
        whole = ["@event 7 10 wifi 1 4000 ", "@event 8 11 app 1 4000 timer",
                 '@history {"before":0,"next":9,"first":7,"end":9,"holds":2730,"now_ds":20}']
        link.lines.side_effect = [whole[1:], whole]
        rows, end = history.collect(link)
        self.assertEqual([r["seq"] for r in rows], [7, 8])
        self.assertEqual(link.send.call_count, 2)
        self.assertIn("timer", history.report(rows, end))


if __name__ == "__main__":
    unittest.main()
