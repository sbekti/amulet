"""Recorder: needs the app and a FAT32 card. Every recording it makes, it deletes."""
import re

import pytest

from charm import until
from fixtures import CHECK, DELETE, FORWARD_10, PAUSE, PLAY
from test_alarm import alarms, ring_asleep  # noqa: F401 (a fixture)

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
    close(board)
    if board.ui(name="home.timer").exists():
        board.ui(name="home.timer").tap()
        board.ui(text="Recording").wait(START_S)
        right(board)
        board.expect("saved after", START_S)
        close(board)


def close(board):
    board.reply(">app.stop", "app")
    board.go("face")


def delete_the_last(board):
    """Finds what was just saved in the list, plays it and deletes it: that one or none."""
    saved = board.expect(r"-(\d\d)(\d\d)\d\d(?:-\d+)?\.opus saved after (\d+) s, (\d+) ms lost", START_S)
    hour, minute, seconds, lost = map(int, saved.groups())
    assert seconds >= SOME_S and lost == 0

    board.ui(text="Recorder").wait()
    until(lambda: recordings(board), START_S, "the list")
    lengths = tuple(f" / {s // 60:02}:{s % 60:02}" for s in (seconds, seconds + 1))   # the list rounds
    board.press(240, 380)   # the first one
    board.ui(text=FORWARD_10).wait()
    shown = [item["text"] for item in board.query()]   # never delete another
    times = {f"{hour:02}:{minute:02}", f"{hour % 12 or 12}:{minute:02} {'AM' if hour < 12 else 'PM'}"}
    assert times & set(shown) and any(text.endswith(lengths) for text in shown), shown
    until(lambda: board.ui(text=PAUSE).exists(), START_S, "it playing")
    board.ui(text=DELETE).tap()
    board.ui(text="Delete this recording?").wait()
    board.ui(text=CHECK).tap()
    board.ui(text="Recorder").wait(START_S)
    until(lambda: not times & {item["text"] for item in board.query() if item["role"] == "button"}, START_S, "it gone from the list")


def test_record_leave_sleep_and_play(board, recorder):
    right(board)
    board.ui(text="Recording").wait(START_S)
    until(lambda: board.ui(text="00:02").exists(), START_S, "the time going on")
    board.ui(text=PAUSE).tap()
    board.ui(text="Paused").wait()
    board.ui(text=PLAY).tap()
    board.ui(text="Recording").wait()

    board.swipe("home")   # it goes on, and Talk is refused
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
    delete_the_last(board)


def test_an_alarm_rings_while_it_records(board, recorder, alarms):  # noqa: F811
    right(board)
    board.ui(text="Recording").wait(START_S)
    board.swipe("home")
    ring_asleep(board, alarms)
    board.ui(text="Stop").tap()
    board.ui(name="home.timer").tap()
    board.ui(text="Recording").wait(START_S)
    right(board)
    delete_the_last(board)
