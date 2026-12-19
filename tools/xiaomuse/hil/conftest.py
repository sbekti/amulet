"""The board under test, for xm hil.

The tests drive the bench console of a dev build (MUSE_BENCH=1): '>word' lines
and single-key hooks, as esp32/components/muse/muse_input.c reads them.
pytest-embedded owns the port; Board wraps its Dut with the board's words.
"""
from contextlib import ExitStack
import json
import re
import struct
import sys
import termios
import time
import zlib
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "esp32" / "tools" / "muse"))
sys.path.insert(0, str(ROOT / "tools/xiaomuse/bench"))

from fixtures import find as find_on_screen  # noqa: E402 (from the bench folder above)
from snap import decode_snapshot  # noqa: E402

HEARTBEAT = (r"hb t=\d+s .*?wifi=(\w+) ws=(\w+) raw=(\w+) .*?"
             r"int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K")
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")
RENDER_S = 1.0   # a page switch is drawn on the UI task's next frames
PRESS_S = 0.3   # a tap takes ~80 ms; the next one sent sooner is refused as busy
SHOT_TIMEOUT_S = 20   # 480x480 RGB565 as base64 lines: about 3 s over USB Serial/JTAG


def write_png(path: Path, w: int, h: int, rgb565: bytes):
    rows = b"".join(
        b"\0" + bytes(c for v in struct.unpack_from(f"<{w}H", rgb565, y * w * 2)
                      for c in ((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3))
        for y in range(h))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def pytest_addoption(parser):
    parser.addoption("--out", default="hil-out", help="where screenshots go")


class Board:
    def __init__(self, dut, out: Path):
        self.dut = dut
        self.out = out

    def send(self, line: str):
        self.dut.write(line)

    def expect(self, pattern: str, timeout: float) -> tuple[str, re.Match]:
        """Waits for the regex; returns the log it read through and the match, as text."""
        m = self.dut.expect(pattern, timeout=timeout)
        text = (self.dut.pexpect_proc.before + m.group(0)).decode("utf-8", "replace")
        return text, re.search(pattern, m.group(0).decode("utf-8", "replace"))

    def ask(self, line: str, answer: str, timeout: float = 5) -> re.Match:
        self.send(line)
        return self.expect(answer, timeout)[1]

    def go(self, page: str):
        """page=face|settings|settings/<page>: there at once, as input for the menu's 30 s close."""
        self.ask(f">page={page}", rf"mg.bench: page {re.escape(page)}\r?\n")
        time.sleep(RENDER_S)

    def tap(self, control: str):
        """A named control (tap= in muse_input.c), as a finger: fails unless it was on the screen and pressed."""
        what = "a passcode key" if control.startswith("pass.") else control   # mg.bench never names a key
        outcome = self.ask(f">tap={control}", rf"tap {re.escape(what)}: (.+?)\r?\n").group(1)
        assert outcome.startswith("pressed"), f"tap {control}: {outcome}"
        time.sleep(PRESS_S)

    def find(self, text: str):
        """The centre of the row or button showing TEXT, or None when it isn't on the screen."""
        return find_on_screen(lambda line: json.loads(self.ask(line, r"@find (\{.*\})\r?\n").group(1)), text)

    def press_text(self, text: str):
        """A finger on the row or button showing TEXT: fails unless it's on the screen."""
        at = self.find(text)
        assert at, f"{text!r} isn't on the screen"
        self.press(*at)

    def press(self, x: int, y: int):
        outcome = self.ask(f">press={x},{y}", r"press \d+ ms: (.+?)\r?\n").group(1)
        assert outcome.startswith("pressed"), f"press {x},{y}: {outcome}"
        time.sleep(PRESS_S)

    def heartbeat(self, timeout: float = 65) -> dict:   # every 5 s, or 60 s while unpaired
        m = self.expect(HEARTBEAT, timeout)[1]
        link = dict(zip(("wifi", "ws", "raw"), m.groups()[:3]))
        heap = zip(("int_free", "int_largest", "int_min", "dma_free", "dma_largest"), m.groups()[3:])
        return link | {k: int(v) * 1024 for k, v in heap}

    def status(self) -> dict:
        # To the line's end: a line still arriving can end in "}" too.
        return json.loads(self.ask(">status", r"@status (\{.*\})\r?\n").group(1))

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
    # pytest-embedded opens the port for each test. Closing it drops DTR, and DTR low with RTS high resets
    # the chip: keep the lines as they are on close.
    attrs = termios.tcgetattr(dut.serial.proc.fd)
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(dut.serial.proc.fd, termios.TCSANOW, attrs)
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
            '<!doctype html><title>Watch screens</title><style>body{display:flex;flex-wrap:wrap;'
            'background:#18181b;color:white;font:16px system-ui}figure{margin:12px}</style>\n'
            + "\n".join(cards))
