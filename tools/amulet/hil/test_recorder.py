"""Recorder: needs the app and a FAT32 card. Every recording it makes, it deletes."""
import re

import pytest

from charm import until
from fixtures import CHECK, DELETE, PAUSE, PLAY

START_S = 10        # the card
SLEEP_S = 5
SOME_S = 3


def recordings(board) -> list[str]:
    """The lengths shown, the newest first."""
    return [item["text"] for item in board.query() if re.fullmatch(r"(\d\d:)?\d\d:\d\d", item["text"])]


def right(board):
    board.ask(">key=talk,100", "key talk released")


@pytest.fixture
def recorder(board):
    board.swipe("up")
    board.ui(text="Recorder").scroll_into_view().tap()
    until(lambda: board.reply(">app.status", "app")["payload"].get("id") == "recorder", START_S, "Recorder starting")
    if board.ui(text="Try Again").exists():
        pytest.skip("no FAT32 card")
    yield
    if board.ui(name="home.timer").exists():
        board.ui(name="home.timer").tap()
    if board.ui(text="Recording").exists() or board.ui(text="Paused").exists():
        right(board)
    board.swipe("home")


def test_record_leave_sleep_and_play(board, recorder):
    right(board)
    board.ui(text="Recording").wait(START_S)
    until(lambda: board.ui(text="00:02").exists(), START_S, "the time going on")
    board.ui(text=PAUSE).tap()
    board.ui(text="Paused").wait()
    board.ui(text=PLAY).tap()
    board.ui(text="Recording").wait()

    board.swipe("back")   # it goes on, and Talk is refused
    board.swipe("home")
    board.ui(name="home.timer").wait()
    board.ask(">key=talk", "key talk released")
    board.ui(text="Stop it before you talk or call.").wait()
    board.ui(text="OK").tap()

    board.ask(">key=power", "key power pressed")
    until(lambda: board.screen() == "asleep", SLEEP_S, "the screen off")
    board.ask(">wake", "@wake")
    board.ui(name="home.timer").tap()
    board.ui(text="Recording").wait(START_S)
    right(board)
    saved = board.expect(r"saved after (\d+) s, (\d+) ms lost", START_S)
    assert int(saved.group(1)) >= SOME_S and saved.group(2) == "0"

    board.ui(text="Recorder").wait()
    until(lambda: recordings(board), START_S, "the list")
    board.press(240, 380)   # the first one
    board.ui(text="+15").wait()
    until(lambda: board.ui(text=PAUSE).exists(), START_S, "it playing")
    board.ui(text=DELETE).tap()
    board.ui(text="Delete this recording?").wait()
    board.ui(text=CHECK).tap()
    board.ui(text="Recorder").wait(START_S)
