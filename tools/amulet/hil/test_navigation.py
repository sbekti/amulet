"""Quick Settings comes from the top edge of any screen, and going back returns to what a screen was opened from."""
from fixtures import PAUSE, PLAY


def page(board):
    return board.ask(">page?", r"@page (\S+)\r?\n").group(1)


def app(board):
    return board.reply(">app.status", "app")["payload"].get("app")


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
    last = board.reply(">app.list", "app")["payload"]["apps"][-1]   # beside Activity, so on the same screen
    board.ui(text=last["name"]).tap()
    assert app(board) == last["id"]
    board.swipe("back")
    assert app(board) is None and store.wait()["y"] == place
    board.swipe("home")
    store.wait_gone()
