"""The board under test, for amulet hil: the charm's console, with Developer on, as muse_input.c reads it."""
import re
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/amulet/bench"))

from charm import Charm, until  # noqa: E402
from link import CACHE, CONSOLE, Link  # noqa: E402

LOGS = CACHE / "hil/logs"
HEARTBEAT = (r"hb t=\d+s .*?wifi=(\w+) ws=(\w+) raw=(\w+) .*?"
             r"int=(\d+)K/(\d+)K min=(\d+)K .*?dma=(\d+)K/(\d+)K")
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")


class Board(Charm):
    """The charm (charm.py) over the shared console, with the board's own reports."""

    ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset

    def __init__(self, link):
        super().__init__(link.send, link.expect)
        self.link = link

    def log_until(self, pattern: str, timeout: float) -> str:
        """The log read through the first line that matches PATTERN."""
        log = ""
        for line in self.link.lines(timeout):
            log += line + "\n"
            if re.search(pattern, line):
                return log
        raise TimeoutError(f"no {pattern!r} within {timeout} s")

    def heartbeat(self, timeout: float = 65) -> dict:   # every 5 s, or 60 s while unpaired
        m = self.expect(HEARTBEAT, timeout)
        link = dict(zip(("wifi", "ws", "raw"), m.groups()[:3]))
        heap = zip(("int_free", "int_largest", "int_min", "dma_free", "dma_largest"), m.groups()[3:])
        return link | {k: int(v) * 1024 for k, v in heap}

    def status(self) -> dict:
        return self.reply(">status", "status")

    def user_settings(self) -> dict:
        device = self.status()["device"]
        return {k: device[k] for k in USER_SETTINGS}

    def screen(self) -> str:
        return self.ask(">wake?", r"screen (awake|asleep|dark)").group(1)

    def restart(self):
        self.send(">restart")
        self.await_restart()

    def await_restart(self):
        """The charm restarts: until its console answers again, with the screen on."""
        self.log_until(self.ROM_RESET, 15)
        until(self._answers, 30, "the console after the restart")
        self.idle()

    def _answers(self) -> bool:
        try:
            return bool(self.ask(">wake", "@wake", 1))
        except TimeoutError:
            return False

    def open_settings(self):
        self.swipe("down")
        self.ui(name="quick.settings").tap()
        self.ui(text="Wi-Fi").wait()


def pytest_addoption(parser):
    parser.addoption("--link", choices=CONSOLE, default="usb")


def pytest_collection_modifyitems(config, items):
    if config.getoption("link") == "wifi":
        for item in items:
            if item.get_closest_marker("usb"):
                item.add_marker(pytest.mark.skip(reason="needs the USB cable"))


@pytest.fixture
def link(request):
    """The console, and what the charm said during the test in LOGS."""
    LOGS.mkdir(parents=True, exist_ok=True)
    with open(LOGS / f"{request.node.name}.log", "wb", buffering=0) as log:
        link = Link(request.config.getoption("link"), log)
        yield link
        link.close()


@pytest.fixture
def board(link):
    board = Board(link)
    before = board.user_settings()
    board.ask(">wake", "@wake")
    board.idle()   # a screen that was asleep refuses pages for a moment
    board.go("face")
    try:
        yield board
    finally:
        board.ask(">wake", "@wake")
        board.idle()
        board.go("face")
        assert board.user_settings() == before, "the test changed the user's settings"


@pytest.fixture
def no_standby(board):
    """The screen turns off at its timeout, also on the charger."""
    before = board.reply(">ambient", "ambient")["standby"]
    board.reply(">standby=0", "ambient")
    try:
        yield
    finally:
        board.reply(f">standby={before}", "ambient")
