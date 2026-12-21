"""The board under test, for amulet hil.

The tests drive the bench console of a bench build: '>word' lines and single-key
hooks, as esp32/components/muse/muse_input.c reads them. pytest-embedded reads
the bench server's socket (amulet hil); Board wraps its Dut with the board's words.
"""
import re
import sys
from pathlib import Path

import pexpect
import pytest
import serial

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/amulet/bench"))

from charm import Charm  # noqa: E402

serial.protocol_handler_packages.append("benchurl")   # amulet hil's --port bench://

HEARTBEAT = (r"hb t=\d+s .*?wifi=(\w+) ws=(\w+) raw=(\w+) .*?"
             r"int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K")
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")


class Board(Charm):
    """The charm (charm.py) over pytest-embedded's dut, with the board's own reports."""

    def __init__(self, dut, send=None):
        super().__init__(send or dut.write, self._expect)
        self.dut = dut

    def _expect(self, pattern: str, timeout: float) -> re.Match:
        try:
            m = self.dut.expect(pattern, timeout=timeout)
        except pexpect.TIMEOUT as e:
            raise TimeoutError(f"no {pattern!r} within {timeout} s") from e
        if isinstance(m.group(0), str):
            return m
        return re.search(pattern, m.group(0).decode("utf-8", "replace"))

    def log_until(self, pattern: str, timeout: float) -> str:
        """The log read through the first match of PATTERN, as text."""
        m = self.dut.expect(pattern, timeout=timeout)
        return (self.dut.pexpect_proc.before + m.group(0)).decode("utf-8", "replace")

    def heartbeat(self, timeout: float = 65) -> dict:   # every 5 s, or 60 s while unpaired
        m = self.expect(HEARTBEAT, timeout)
        link = dict(zip(("wifi", "ws", "raw"), m.groups()[:3]))
        heap = zip(("int_free", "int_largest", "int_min", "dma_free", "dma_largest"), m.groups()[3:])
        return link | {k: int(v) * 1024 for k, v in heap}

    def status(self) -> dict:
        return self.reply(">status", "status", read=True)

    def user_settings(self) -> dict:
        device = self.status()["device"]
        return {k: device[k] for k in USER_SETTINGS}

    def screen(self) -> str:
        return self.ask(">wake?", r"screen (awake|asleep|dark)").group(1)

    def open_settings(self):
        self.swipe("down")
        self.ui(name="quick.settings").tap()
        self.ui(text="Wi-Fi").wait()


def pytest_addoption(parser):
    parser.addoption("--wireless", action="store_true", help="Use the paired Wi-Fi bench")


@pytest.fixture
def board(request):
    if request.config.getoption("--wireless"):
        from link import Link
        link = Link("wifi")
        request.addfinalizer(link.sock.close)
        board = Board(link, link.send)
    else:
        board = Board(request.getfixturevalue("dut"))
    before = board.user_settings()
    board.ask(">wake", "@wake")
    board.go("face")
    try:
        yield board
    finally:
        board.go("face")
        assert board.user_settings() == before, "the test changed the user's settings"
