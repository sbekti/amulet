"""Apps: turned on in this profile, the apps list, and the ways home (CONFIG_MUSE_APPS_NAV).

Needs tools/amulet/hil/build/hello.wasm: amulet app esp32/components/muse_apps/sdk/examples/hello.c
"""
import time
from pathlib import Path

import pytest

from charm import until
from fixtures import temporary_app

HELLO = Path(__file__).resolve().parent / "build" / "hello.wasm"
HOLD_S = 2.5   # past the buttons' long press


def app_line(board, line: str, timeout: float = 5) -> dict:
    """One console app line and its "@app {...}" answer."""
    return board.reply(line, "app", timeout)


def app_status(board) -> dict:
    result = app_line(board, ">app.status")
    return result.get("payload", result)


def launcher_open(board) -> bool:
    return app_status(board)["state"] == "launcher"


def running(board) -> bool:
    return app_status(board)["state"] == "running"


def run(board, app_id: str):
    assert app_line(board, f">app.run={app_id}")["ok"]
    board.idle()


def page(board) -> str:
    return board.ask(">page?", r"@page (\S+)\r?\n").group(1)


def same_place(a: dict, b: dict) -> bool:
    """Within the pixel or two a scroll's settling rounds to."""
    return abs(a["x"] - b["x"]) <= 2 and abs(a["y"] - b["y"]) <= 2


def install(board, wasm: Path, app_id: str, name: str):
    board.fixtures.enter_context(temporary_app(lambda line: app_line(board, line, 30), app_id, name, wasm))


@pytest.fixture
def apps(board):
    """The board with Hello installed, the screen awake on the home screen and no app or list showing."""
    assert HELLO.exists(), f"no {HELLO}: amulet app esp32/components/muse_apps/sdk/examples/hello.c"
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
    run(apps, "hello")
    app_line(apps, ">app.press=second,down")
    time.sleep(HOLD_S)
    app_line(apps, ">app.press=second,up")
    apps.idle()
    assert not running(apps)
    assert not launcher_open(apps)   # home, not back on the list


def test_swipe_up_opens_list(apps):
    volume = apps.user_settings()["volume"]
    apps.swipe("up")
    assert launcher_open(apps)
    assert apps.user_settings()["volume"] == volume


def test_edge_swipe_closes_app_to_home(apps):
    run(apps, "hello")
    apps.swipe("home")
    assert not running(apps)
    assert not launcher_open(apps)


def test_key3_hold_keeps_the_app(apps):
    run(apps, "hello")
    app_line(apps, ">app.press=talk,down")
    time.sleep(HOLD_S)
    app_line(apps, ">app.press=talk,up")
    assert running(apps)


def test_swipe_down_closes_list(apps):
    apps.swipe("up")
    assert launcher_open(apps)
    apps.swipe("down")
    assert not launcher_open(apps)


def test_tapping_a_row_opens_its_app(apps):
    apps.swipe("up")
    assert launcher_open(apps)
    apps.ui(text="Hello").tap()
    assert running(apps)


def test_settings_opens_from_the_list_and_swipes_back(apps):
    apps.swipe("up")
    assert launcher_open(apps)
    apps.ui(text="Settings").scroll_into_view().tap()
    assert page(apps) == "settings"
    assert not launcher_open(apps)
    apps.swipe("back")
    assert page(apps) == "face"


def test_swipe_up_over_a_card_does_nothing(apps):
    apps.tap("home.speaker")   # the volume card, on the top layer over the whole screen
    card = apps.ui(name="home.volume").wait()
    x = card["x"] + card["w"] // 2
    apps.press(x, card["y"] * 3 // 4, x, card["y"] // 4, 300)   # up the backdrop, above the card
    assert not launcher_open(apps)
    apps.ui(name="home.volume").wait_gone(5)   # the card closes itself


def test_quick_settings_swipes_down_and_mutes(apps):
    apps.swipe("down")   # on the face
    assert page(apps) == "quick"
    assert apps.user_settings()["speaker"]
    apps.ui(name="quick.speaker").tap()
    assert not apps.user_settings()["speaker"]
    apps.ui(name="quick.speaker").tap()
    assert apps.user_settings()["speaker"]
    apps.swipe("up")   # closes it
    assert page(apps) == "face"


def test_right_closes_list_and_quick_settings(apps):
    for opening in ("up", "down"):   # the apps list, then Quick Settings
        apps.swipe(opening)
        assert launcher_open(apps) if opening == "up" else page(apps) == "quick"
        apps.swipe("back")
        assert not launcher_open(apps) and page(apps) == "face"


def test_settings_reopens_at_top(apps):
    apps.go("settings")
    apps.swipe("up")
    apps.swipe("home")
    assert page(apps) == "face"
    apps.go("settings")
    apps.ui(text="Wi-Fi").tap()   # Settings' first row: there only if Settings opened at its top
    assert page(apps) == "settings/wifi"
    apps.swipe("back")
    assert page(apps) == "settings"


MID_SLIDE_S = 0.15   # after a tap is sent: the tap takes 80 ms, the page's slide the 200 ms after it


def test_a_page_left_while_it_slides_in(apps):
    apps.go("settings")
    row = apps.ui(text="Wi-Fi").wait()
    x, y = row["x"] + row["w"] // 2, row["y"] + row["h"] // 2
    apps.ask(f">press={x},{y}", r"press \d+ ms: pressed")   # no idle wait: the back swipe lands mid-slide
    time.sleep(MID_SLIDE_S)
    apps.swipe("back", ms=150)
    assert page(apps) == "settings"
    assert same_place(apps.ui(text="Wi-Fi").wait(), row)   # at rest where it was


def test_settings_comes_back_where_it_was_scrolled(apps):
    apps.go("settings")
    system = apps.ui(text="System").scroll_into_view()
    # LVGL's scroll momentum can outlast the touch and the last animation.
    until(lambda: system.wait()["y"] == system.wait()["y"], 3, "Settings scroll to settle")
    before = system.wait()
    system.tap()
    assert page(apps) == "settings/system"
    apps.swipe("back")
    assert page(apps) == "settings"
    assert same_place(system.wait(), before)
