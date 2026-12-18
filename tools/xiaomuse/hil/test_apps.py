"""Apps: turned on in this profile, the apps list, and the ways home (CONFIG_MUSE_APPS_NAV).

Needs tools/xiaomuse/hil/build/hello.wasm: xm app esp32/components/muse_apps/sdk/examples/hello.c
"""
import base64
import json
import struct
import time
from pathlib import Path

import pytest

from test_passcode import pass_state, set_code

HELLO = Path(__file__).resolve().parent / "build" / "hello.wasm"
PIECE = 768   # base64 characters per console line, as tools/muse/app.py sends them
RENDER_S = 1.0
SLIDE_S = 0.4   # the list's 200 ms slide, and a frame or two


def app_line(board, line: str, timeout: float = 5) -> dict:
    """One console app line and its "@app {...}" answer."""
    board.send(line)
    return json.loads(board.expect(r"@app (\{.*\})\r?\n", timeout)[1].group(1))


def app_status(board) -> dict:
    result = app_line(board, ">app.status")
    return result.get("payload", result)


def launcher_open(board) -> bool:
    return app_status(board)["state"] == "launcher"


def running(board) -> bool:
    return app_status(board)["state"] == "running"


def install(board, wasm: Path, app_id: str, name: str):
    """As tools/muse/app.py --install-file: the file in base64 pieces, then the install line."""
    text = base64.b64encode(wasm.read_bytes()).decode()
    assert app_line(board, ">app.begin").get("ok")
    for i in range(0, len(text), PIECE):
        assert app_line(board, ">app+=" + text[i:i + PIECE]).get("ok")
    assert app_line(board, f">app.install.upload={app_id} {name}", 30).get("ok")


def drag(board, x1: int, y1: int, x2: int, y2: int, ms: int = 300):
    """A finger down at (x1, y1), moved to (x2, y2) over ms, lifted (LVGL's coordinates)."""
    outcome = board.ask(f">press={x1},{y1},{x2},{y2},{ms}", r"press \d+ ms: (.+?)\r?\n").group(1)
    assert outcome.startswith("pressed"), f"drag {x1},{y1} -> {x2},{y2}: {outcome}"
    time.sleep(ms / 1000 + RENDER_S)


@pytest.fixture
def apps(board):
    """The board with Hello installed, the screen awake on the home screen and no app or list showing."""
    assert HELLO.exists(), f"no {HELLO}: xm app esp32/components/muse_apps/sdk/examples/hello.c"
    listed = app_line(board, ">app.list")
    assert listed.get("ok"), f"apps are off: {listed}"
    ids = [a.get("id") for a in listed.get("payload", listed).get("apps", [])]
    if "hello" not in ids:
        install(board, HELLO, "hello", "Hello")
    app_line(board, ">app.stop")
    board.ask(">wake", "@wake")
    board.go("face")
    yield board
    app_line(board, ">app.stop")


def test_apps_on_and_registered(apps):
    hb = apps.heartbeat()
    assert (hb["ws"], hb["raw"]) == ("up", "up")
    assert hb["dma_free"] >= 24 * 1024


def test_boot_hold_closes_app_to_home(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    assert running(apps)
    app_line(apps, ">app.press=second,down")
    time.sleep(2.5)
    app_line(apps, ">app.press=second,up")
    time.sleep(RENDER_S)
    assert not running(apps)
    assert not launcher_open(apps)   # home, not back on the list


def test_swipe_up_opens_list(apps):
    volume = apps.user_settings()["volume"]
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    assert apps.user_settings()["volume"] == volume


def test_swipe_up_on_locked_face_does_nothing(apps):
    if not pass_state(apps).startswith("off"):
        pytest.skip("the board has a passcode: this test would erase it")
    set_code(apps)
    try:
        apps.ask(">pass lock", "@pass on locked")
        apps.go("face")
        drag(apps, 240, 360, 240, 200)
        assert not launcher_open(apps)
    finally:
        apps.ask(">pass clear", "@pass off")


def test_edge_swipe_closes_app_to_home(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    assert running(apps)
    drag(apps, 240, 470, 240, 330)
    assert not running(apps)
    assert not launcher_open(apps)


def test_edge_swipe_closes_list(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    drag(apps, 240, 470, 240, 330)
    time.sleep(SLIDE_S)
    assert not launcher_open(apps)


def test_key3_hold_keeps_the_app(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    app_line(apps, ">app.press=talk,down")
    time.sleep(2.5)
    app_line(apps, ">app.press=talk,up")
    assert running(apps)


def column(raw: bytes, w: int, x: int) -> list[int]:
    """The RGB565 values down column x of a w-wide frame (Board.shot's bytes)."""
    return [struct.unpack_from("<H", raw, (y * w + x) * 2)[0] for y in range(len(raw) // (2 * w))]


def test_swipe_down_closes_list(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    drag(apps, 240, 120, 240, 300)
    time.sleep(SLIDE_S)
    assert not launcher_open(apps)


def test_list_closes_itself_after_30_s(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    time.sleep(32)
    assert not launcher_open(apps)


def test_list_rows_are_pills(apps):
    drag(apps, 240, 360, 240, 200)
    time.sleep(SLIDE_S)
    raw = apps.shot("apps-list")
    pill = (0x1C >> 3) << 11 | (0x1C >> 2) << 5 | 0x1E >> 3   # #1C1C1E
    assert column(raw, 480, 120).count(pill) >= 40, "no filled row under x=120"


def test_tapping_a_row_opens_its_app(apps):
    drag(apps, 240, 360, 240, 200)
    time.sleep(SLIDE_S)
    assert launcher_open(apps)
    apps.press(240, 110)   # the first row's middle, under the "Apps" title
    time.sleep(RENDER_S)
    assert running(apps)


def test_swipe_up_over_a_card_does_nothing(apps):
    apps.tap("home.speaker")   # the volume card, on the top layer over the whole screen
    drag(apps, 240, 200, 240, 60)   # on its backdrop, above the card and its slider
    assert not launcher_open(apps)
    time.sleep(3.5)   # the card closes itself


def test_edge_swipe_on_the_keypad_keeps_the_app(apps):
    if not pass_state(apps).startswith("off"):
        pytest.skip("the board has a passcode: this test would erase it")
    set_code(apps)
    try:
        app_line(apps, ">app.run=hello")
        time.sleep(RENDER_S)
        apps.ask(">pass lock", "@pass on locked")
        time.sleep(RENDER_S)
        drag(apps, 240, 470, 240, 330)
        assert running(apps)
    finally:
        apps.ask(">pass clear", "@pass off")
