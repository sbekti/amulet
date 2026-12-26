"""Quick Settings comes from the top edge of any screen, and going back returns to what a screen was opened from."""
import pytest

from fixtures import PAUSE, PLAY

from charm import until

START_S = 5   # a large app takes most of a second


def page(board):
    return board.page()


def app(board):
    return board.reply(">app.status", "app")["payload"].get("app")


def started(board, name):
    """Loaded too: a swipe before that is on the screen the app replaces."""
    lines = board.reply(">app.logs", "app")["payload"]["lines"]
    return app(board) == name and bool(lines) and " running: " in lines[-1]


def test_quick_settings_over_an_app(board):
    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).tap()
    board.ui(text=PAUSE).wait()
    board.swipe("down")
    assert page(board) == "quick" and app(board) == "pomodoro"
    board.ui(name="quick.settings").tap()
    assert page(board) == "settings"
    board.swipe("back")
    assert page(board) == "face" and app(board) == "pomodoro"
    board.ui(text=PAUSE).tap()   # the app has the touch again
    board.ui(text=PLAY).wait()
    board.swipe("down")
    board.swipe("home")          # up closes Quick Settings
    assert page(board) == "face" and app(board) == "pomodoro"
    board.swipe("home")
    assert app(board) is None


def test_the_apps_list_keeps_its_place(board):
    board.swipe("up")
    store = board.ui(text="App Store").scroll_into_view()
    place = store.wait()["y"]
    board.ui(text="Activity").tap()
    assert page(board) == "settings/activity"
    board.swipe("down")
    assert page(board) == "quick"
    board.swipe("up")
    assert page(board) == "settings/activity"
    board.swipe("back")
    assert page(board) == "face" and store.wait()["y"] == place
    store.tap()
    board.swipe("back")
    assert store.wait()["y"] == place
    board.swipe("down")
    assert page(board) == "quick"
    board.swipe("back")
    assert page(board) == "face" and store.wait()["y"] == place
    # Near Activity, so on the same screen. Spectrum restarts the charm to open.
    last = [a for a in board.reply(">app.list", "app")["payload"]["apps"] if a["id"] != "spectrum"][-1]
    board.ui(text=last["name"]).tap()
    until(lambda: started(board, last["id"]), START_S, "the app starting")
    board.swipe("back")
    assert app(board) is None and store.wait()["y"] == place
    board.swipe("home")
    store.wait_gone()


@pytest.fixture
def swipes(board):
    """What the sides of Home open, put back after the test."""
    before = board.reply(">swipes?", "swipes")
    try:
        yield lambda: board.reply(">swipes?", "swipes")
    finally:
        for side, opens in before.items():
            board.reply(f">swipe.{side}={opens}", "swipes")


def choose(board, cell, side):
    board.swipe("up")
    board.ui(text=cell).scroll_into_view().hold()
    board.ui(text=f"Home Swipe {side}").scroll_into_view().tap()
    board.swipe("home")


def test_a_side_of_home_opens_what_was_chosen(board, swipes):
    board.reply(">swipe.left=", "swipes")
    board.reply(">swipe.right=", "swipes")
    board.swipe("next")
    board.swipe("back")
    assert page(board) == "face" and app(board) is None

    choose(board, "Pomodoro", "Left")
    choose(board, "Settings", "Right")
    assert swipes() == {"left": "pomodoro", "right": "@settings"}
    board.swipe("next")
    until(lambda: started(board, "pomodoro"), START_S, "Pomodoro starting")
    board.swipe("back")
    assert page(board) == "face" and app(board) is None
    board.swipe("back")
    assert page(board) == "settings"
    board.swipe("back")
    assert page(board) == "face"

    choose(board, "Settings", "Left")    # it takes the side
    assert swipes() == {"left": "@settings", "right": "@settings"}
    choose(board, "Settings", "Left")
    assert swipes() == {"left": "", "right": "@settings"}


def test_the_app_store_goes_back_to_home(board, swipes):
    board.reply(">swipe.left=@store", "swipes")
    board.swipe("next")
    board.ui(text="App Store").wait()
    board.swipe("back")
    board.ui(text="App Store").wait_gone()
    assert page(board) == "face"
    board.swipe("up")   # the grid, not the store it was opened as
    board.ui(text="Activity").scroll_into_view()
    board.swipe("home")


@pytest.mark.parametrize("button, card", [("quick.speaker", "home.volume"), ("quick.brightness", "home.brightness")])
def test_a_hold_in_quick_settings_opens_the_slider(board, button, card):
    before = board.user_settings()
    board.swipe("down")
    board.ui(name=button).hold()
    board.ui(name=card).wait()
    board.ui(name=card).wait_gone()   # by itself
    assert board.page() == "quick"
    assert board.user_settings() == before   # a hold isn't a tap: not muted
    board.swipe("up")


def test_a_hold_on_wifi_opens_its_page(board):
    board.swipe("down")
    board.ui(name="quick.wifi").hold()
    assert board.page() == "settings/wifi"
    assert board.status()["device"]["wifi"]["state"] == "connected"   # still on
