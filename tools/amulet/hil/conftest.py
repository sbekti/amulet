"""The board under test, for amulet hil.

The tests drive the bench console of a bench build: '>word' lines and single-key
hooks, as esp32/components/muse/muse_input.c reads them. pytest-embedded reads
the bench server's socket (amulet hil); Board wraps its Dut with the board's words.
"""
from contextlib import ExitStack
import re
import sys
from pathlib import Path

import pexpect
import pytest
import serial

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "esp32" / "tools" / "muse"))
sys.path.insert(0, str(ROOT / "tools/amulet/bench"))

from link import write_png  # noqa: E402
from snap import decode_snapshot  # noqa: E402
from charm import Charm  # noqa: E402

serial.protocol_handler_packages.append("benchurl")   # amulet hil's --port bench://

HEARTBEAT = (r"hb t=\d+s .*?wifi=(\w+) ws=(\w+) raw=(\w+) .*?"
             r"int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K")
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")
SHOT_TIMEOUT_S = 20   # 480x480 RGB565 as base64 lines: about 3 s over USB Serial/JTAG


def pytest_addoption(parser):
    parser.addoption("--out", default="hil-out", help="where screenshots go")


class Board(Charm):
    """The charm (charm.py) over pytest-embedded's dut, with the board's own reports."""

    def __init__(self, dut, out: Path):
        super().__init__(dut.write, self._expect)
        self.dut = dut
        self.out = out

    def _expect(self, pattern: str, timeout: float) -> re.Match:
        try:
            m = self.dut.expect(pattern, timeout=timeout)
        except pexpect.TIMEOUT as e:
            raise TimeoutError(f"no {pattern!r} within {timeout} s") from e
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

    def shot(self, name: str) -> bytes:
        """The frame as LVGL drew it (before the panel's own turn), saved as NAME.png; returns its RGB565."""
        self.send("p")
        self.dut.expect_exact(b"SNAP BEGIN", timeout=SHOT_TIMEOUT_S)
        self.dut.expect_exact(b"SNAP END", timeout=SHOT_TIMEOUT_S)
        body = self.dut.pexpect_proc.before.decode("latin1")
        w, h, raw = decode_snapshot("SNAP BEGIN" + body + "SNAP END\n")
        write_png(self.out / f"{name}.png", w, h, raw)
        return raw


@pytest.fixture
def board(dut, request):
    out = Path(request.config.getoption("--out"))
    out.mkdir(parents=True, exist_ok=True)
    b = Board(dut, out)
    before = b.user_settings()
    with ExitStack() as b.fixtures:
        yield b
    assert b.user_settings() == before, "the test changed the user's settings"


def pytest_sessionfinish(session):
    """Keep a local, portable contact sheet beside the test captures."""
    out = Path(session.config.getoption("--out"))
    shots = sorted(out.glob("*.png"))
    if shots:
        cards = (f'<figure><img src="{p.name}" width="240"><figcaption>{p.stem}</figcaption></figure>'
                 for p in shots)
        (out / "index.html").write_text(
            '<!doctype html><title>Charm screens</title><style>body{display:flex;flex-wrap:wrap;'
            'background:#18181b;color:white;font:16px system-ui}figure{margin:12px}</style>\n'
            + "\n".join(cards))
