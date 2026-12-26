import re

import pytest

from charm import until
from fixtures import CHECK

ON = 1 << 24
MONDAY = 1 << 16
SLEEP_S = 5
NEXT_MINUTE_S = 70
RING_S = 6   # RING_MS: from one sound to the next


@pytest.fixture
def alarms(board):
    """None to start with, and the owner's put back after the test."""
    def ask(line=">alarms?"):
        return board.reply(line, "alarms")["alarms"]
    before, speaker = ask(), board.user_settings()["speaker"]
    ask(">alarms=")
    try:
        yield ask
    finally:
        ask(">alarms=" + ",".join(map(str, before)))
        board.ask(">wake", "@wake")
        if board.ui(text="Stop").exists():
            board.ui(text="Stop").tap()
        if board.user_settings()["speaker"] != speaker:
            set_speaker(board, speaker)


def set_speaker(board, on):
    board.ask(f">speaker={int(on)}", f"cmd speaker={int(on)} -> ok")
    board.ui(name="home.volume").wait()   # its card takes the next press
    board.ui(name="home.volume").wait_gone(10)


def open_app(board):
    board.swipe("up")
    board.ui(text="Alarm").scroll_into_view().tap()


def test_add_repeat_and_delete(board, alarms):
    open_app(board)
    board.ui(text="Add Alarm").wait()
    board.ui(text="Add Alarm").tap()
    board.ui(text=CHECK).wait()
    board.ui(text=CHECK).tap()
    board.ui(text="Repeat").wait()
    assert alarms() == [7 * 60 | ON]
    board.ui(text="Repeat").tap()
    board.ui(text="Monday").tap()
    board.swipe("back")
    board.ui(text="Mon").wait()
    assert alarms() == [7 * 60 | MONDAY | ON]
    board.ui(text="Delete").scroll_into_view().tap()
    board.ui(text="No alarms yet.").wait()
    assert alarms() == []
    board.swipe("back")
    board.swipe("home")


def next_minute(board):
    """In the morning and in the evening: the charm may show 12 hours."""
    clock = min((item for item in board.query() if re.fullmatch(r"\d?\d:\d\d", item["text"])), key=lambda item: item["y"])["text"]
    hour, minute = map(int, clock.split(":"))
    at = (hour % 12 * 60 + minute + 1) % 720
    return [at, at + 720]


def ring_asleep(board, alarms):
    """An alarm for the next minute rings on a dark, muted charm."""
    set_speaker(board, False)
    times = next_minute(board)
    alarms(">alarms=" + ",".join(str(at | ON) for at in times))
    board.ask(">key=power", "key power pressed")
    until(lambda: board.screen() == "asleep", SLEEP_S, "the screen off")
    until(lambda: board.screen() == "awake", NEXT_MINUTE_S, "the alarm", every=1)
    board.ui(text="Snooze").wait()
    board.expect(r"an alarm rang at \d+ %", RING_S)   # written to the speaker, though muted
    return times


def test_rings_on_a_sleeping_muted_charm(board, alarms):
    times = ring_asleep(board, alarms)
    board.ask(">key=aux", "key aux pressed")
    board.ui(text="Snooze").wait_gone()
    board.ui(name="home.timer").wait()
    alarms(">alarms=" + ",".join(map(str, times)))   # off
    board.ui(name="home.timer").wait_gone()
