"""Apps: turned on in this profile, the apps list, and the ways home (CONFIG_MUSE_APPS_NAV).

Needs tools/xiaomuse/hil/build/hello.wasm: xm app esp32/components/muse_apps/sdk/examples/hello.c
"""
import json
import time
from pathlib import Path

import pytest

from fixtures import EDGE_UP, SWIPE_DOWN, SWIPE_RIGHT, SWIPE_UP, scroll_to, temporary_app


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
    drag(apps, *SWIPE_UP)
    assert launcher_open(apps)
    assert apps.user_settings()["volume"] == volume


def test_edge_swipe_closes_app_to_home(apps):
    app_line(apps, ">app.run=hello")
    time.sleep(RENDER_S)
    assert running(apps)
    drag(apps, *EDGE_UP)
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
    drag(apps, *SWIPE_UP)
    assert launcher_open(apps)
    drag(apps, *SWIPE_DOWN)
    assert not launcher_open(apps)


def test_tapping_a_row_opens_its_app(apps):
    drag(apps, *SWIPE_UP)
    assert launcher_open(apps)
    apps.press_text("Hello")
    time.sleep(RENDER_S)
    assert running(apps)


def test_settings_opens_from_the_list_and_swipes_back(apps):
    drag(apps, *SWIPE_UP)
    assert launcher_open(apps)
    apps.press(*scroll_to(apps.find, lambda: drag(apps, *SWIPE_UP), "Settings"))
    time.sleep(RENDER_S)
    assert page(apps) == "settings"
    assert not launcher_open(apps)
    drag(apps, *SWIPE_RIGHT)   # back, out of Settings
    time.sleep(RENDER_S)
    assert page(apps) == "face"


OVER_THE_CARD = (240, 200, 240, 60)   # a swipe up on the volume card's backdrop, above the card and its slider


def test_swipe_up_over_a_card_does_nothing(apps):
    apps.tap("home.speaker")   # the volume card, on the top layer over the whole screen
    drag(apps, *OVER_THE_CARD)
    assert not launcher_open(apps)
    time.sleep(3.5)   # the card closes itself


def page(board) -> str:
    return board.ask(">page?", r"@page (\S+)").group(1)


def test_quick_settings_swipes_down_and_mutes(apps):
    drag(apps, *SWIPE_DOWN)   # on the face
    assert page(apps) == "quick"
    assert apps.user_settings()["speaker"]
    apps.tap("quick.speaker")
    time.sleep(RENDER_S)
    assert not apps.user_settings()["speaker"]
    apps.tap("quick.speaker")
    time.sleep(RENDER_S)
    assert apps.user_settings()["speaker"]
    drag(apps, *SWIPE_UP)   # closes it
    assert page(apps) == "face"


def test_right_closes_list_and_quick_settings(apps):
    for opening in (SWIPE_UP, SWIPE_DOWN):   # the apps list, then Quick Settings
        drag(apps, *opening)
        assert launcher_open(apps) if opening == SWIPE_UP else page(apps) == "quick"
        drag(apps, *SWIPE_RIGHT)
        assert not launcher_open(apps) and page(apps) == "face"


def test_settings_reopens_at_top(apps):
    apps.go("settings")
    drag(apps, *SWIPE_UP)
    drag(apps, *EDGE_UP)
    assert page(apps) == "face"
    apps.go("settings")
    apps.press_text("Wi-Fi")   # Settings' first row: there only if Settings opened at its top
    time.sleep(RENDER_S)
    assert page(apps) == "settings/wifi"
    drag(apps, *SWIPE_RIGHT)
    assert page(apps) == "settings"


MID_SLIDE_S = 0.15   # after a tap is sent: the tap takes 80 ms, the page's slide the 200 ms after it


def test_a_page_left_while_it_slides_in(apps):
    apps.go("settings")
    home = apps.find("Wi-Fi")
    apps.ask(">press={},{}".format(*home), r"press \d+ ms: pressed")
    time.sleep(MID_SLIDE_S)
    drag(apps, *SWIPE_RIGHT, ms=150)
    assert page(apps) == "settings"
    assert apps.find("Wi-Fi") == home   # at rest exactly where it was


def test_settings_comes_back_where_it_was_scrolled(apps):
    apps.go("settings")
    at = scroll_to(apps.find, lambda: drag(apps, *SWIPE_UP), "System")
    apps.press(*at)
    time.sleep(RENDER_S)
    assert page(apps) == "settings/system"
    drag(apps, *SWIPE_RIGHT)
    assert page(apps) == "settings"
    assert apps.find("System") == at
