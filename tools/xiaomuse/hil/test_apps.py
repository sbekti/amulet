"""Apps: turned on in this profile, the apps list, and the ways home (CONFIG_MUSE_APPS_NAV).

Needs tools/xiaomuse/hil/build/hello.wasm: xm app esp32/components/muse_apps/sdk/examples/hello.c
"""
import json
import time
from pathlib import Path

import pytest

from fixtures import inventory, settings_position, temporary_app


HELLO = Path(__file__).resolve().parent / "build" / "hello.wasm"
RENDER_S = 1.0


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
    board.fixtures.enter_context(temporary_app(lambda line: app_line(board, line, 30), app_id, name, wasm))


def drag(board, x1: int, y1: int, x2: int, y2: int, ms: int = 300):
    """A finger down at (x1, y1), moved to (x2, y2) over ms, lifted (LVGL's coordinates)."""
    outcome = board.ask(f">press={x1},{y1},{x2},{y2},{ms}", r"press \d+ ms: (.+?)\r?\n").group(1)
    assert outcome.startswith("pressed"), f"drag {x1},{y1} -> {x2},{y2}: {outcome}"
    time.sleep(ms / 1000 + RENDER_S)


@pytest.fixture
def apps(board):
    """The board with Hello installed, the screen awake on the home screen and no app or list showing."""
    assert HELLO.exists(), f"no {HELLO}: xm app esp32/components/muse_apps/sdk/examples/hello.c"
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


def test_edge_swipe_closes_app_to_home(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    assert running(apps)
    drag(apps, 240, 470, 240, 330)
    assert not running(apps)
    assert not launcher_open(apps)


def test_key3_hold_keeps_the_app(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    app_line(apps, ">app.press=talk,down")
    time.sleep(2.5)
    app_line(apps, ">app.press=talk,up")
    assert running(apps)


def test_swipe_down_closes_list(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    drag(apps, 240, 120, 240, 300)
    assert not launcher_open(apps)


def test_tapping_a_row_opens_its_app(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    apps.press(240, 118)   # first app
    time.sleep(RENDER_S)
    assert running(apps)


def test_settings_opens_from_the_list_and_swipes_back(apps):
    drag(apps, 240, 360, 240, 200)
    assert launcher_open(apps)
    count = len(inventory(lambda line: app_line(apps, line)))
    for _ in range(max(0, count - 1)):
        drag(apps, 240, 400, 240, 100)
    apps.press(240, settings_position(count))
    time.sleep(RENDER_S)
    assert page(apps) == "settings"
    assert not launcher_open(apps)
    drag(apps, 60, 240, 420, 240)   # swipe right: back, out of Settings
    time.sleep(RENDER_S)
    assert page(apps) == "face"


def test_swipe_up_over_a_card_does_nothing(apps):
    apps.tap("home.speaker")   # the volume card, on the top layer over the whole screen
    drag(apps, 240, 200, 240, 60)   # on its backdrop, above the card and its slider
    assert not launcher_open(apps)
    time.sleep(3.5)   # the card closes itself


def page(board) -> str:
    return board.ask(">page?", r"@page (\S+)").group(1)


def test_quick_settings_swipes_down_and_mutes(apps):
    drag(apps, 240, 120, 240, 320)   # swipe down on the face
    assert page(apps) == "quick"
    assert apps.user_settings()["speaker"]
    apps.press(352, 130)   # the speaker button, the first row's third
    time.sleep(RENDER_S)
    assert not apps.user_settings()["speaker"]
    apps.press(352, 130)
    time.sleep(RENDER_S)
    assert apps.user_settings()["speaker"]
    drag(apps, 240, 400, 240, 200)   # swipe up: closed
    assert page(apps) == "face"


def test_right_closes_list_and_quick_settings(apps):
    for start, end in ((360, 200), (120, 320)):
        drag(apps, 240, start, 240, end)
        assert launcher_open(apps) if start == 360 else page(apps) == "quick"
        drag(apps, 30, 220, 350, 220)
        assert not launcher_open(apps) and page(apps) == "face"


def test_settings_reopens_at_top(apps):
    apps.go("settings")
    drag(apps, 240, 400, 240, 100)
    drag(apps, 240, 470, 240, 290)
    assert page(apps) == "face"
    apps.go("settings")
    apps.press(240, 222)   # Sound, the first row
    time.sleep(RENDER_S)
    assert page(apps) == "settings/sound"
    drag(apps, 20, 220, 360, 220)
    assert page(apps) == "settings"
