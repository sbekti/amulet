import re

from fixtures import CLOSE, PAUSE, PLAY, RESET


def test_cancel_reset_keeps_the_timer(board):
    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    left = next(item["text"] for item in board.query() if re.fullmatch(r"\d\d:\d\d", item["text"]))   # above the clock's
    board.ui(text=RESET).tap()
    board.ui(text="Reset Timer?").wait()
    board.ui(text=CLOSE).tap()
    board.ui(text=PLAY).wait()
    board.ui(text=left).wait()
    board.swipe("back")
    board.ui(text="Pomodoro").wait()
    board.swipe("back")
    assert board.ask(">page?", r"@page (\S+)\r?\n").group(1) == "face"


def test_goes_on_after_leaving(board):
    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).tap()
    board.ui(text=PAUSE).wait()
    board.swipe("back")
    board.swipe("back")
    board.ui(name="home.timer").tap()
    board.ui(text=PAUSE).tap()
    board.ui(text=PLAY).wait()
    board.swipe("back")
    board.ui(name="home.timer").wait_gone()
