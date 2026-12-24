"""Left is Back, middle is Home, right is the screen's main action. Holding right to talk isn't tried: Muse would answer."""
from charm import until
from fixtures import PAUSE, PLAY


def press(board, button):
    line = {"left": "aux", "middle": "power", "right": "talk,100"}[button]
    board.ask(f">key={line}", f"key {line} pressed")
    board.idle()


def page(board):
    return board.page()


def test_settings(board):
    board.open_settings()
    board.ui(text="Sound").scroll_into_view().tap()
    assert page(board) == "settings/sound"
    press(board, "right")
    assert page(board) == "settings/sound"
    press(board, "left")
    until(lambda: page(board) == "settings", 3, "Settings")
    press(board, "left")
    until(lambda: page(board) == "face", 3, "Home")
    board.open_settings()
    board.ui(text="Sound").scroll_into_view().tap()
    press(board, "middle")
    until(lambda: page(board) == "face", 3, "Home")
    press(board, "left")
    assert board.screen() == "awake"
    board.ask(">key=power", "key power pressed")   # on battery a dark screen never says it's idle
    until(lambda: board.screen() != "awake", 3, "the screen off")
    board.ask(">key=power", "key power pressed")
    until(lambda: board.screen() == "awake", 3, "the screen on")
    board.idle()


def test_power_menu(board):
    board.swipe("down")
    board.ui(name="quick.power").tap()
    menu = board.ui(text="Power Off")
    menu.wait()
    press(board, "left")
    menu.wait_gone()
    assert page(board) == "quick"
    press(board, "left")
    until(lambda: page(board) == "face", 3, "Home")


def test_apps(board):
    timer = board.ui(text="Pomodoro")
    board.swipe("up")
    timer.scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    press(board, "right")
    board.ui(text=PAUSE).wait()
    press(board, "right")
    board.ui(text=PLAY).wait()
    press(board, "left")
    timer.wait()
    press(board, "left")
    timer.wait_gone()
    board.swipe("up")
    timer.scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    press(board, "middle")
    board.ui(text=PLAY).wait_gone()
    assert board.screen() == "awake" and not timer.exists()
