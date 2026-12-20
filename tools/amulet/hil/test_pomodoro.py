"""The Pomodoro app (apps/pomodoro, built and installed by `amulet app apps/pomodoro/pomodoro.c`) and the speaker device."""
from pathlib import Path

import pytest

from fixtures import CHECK, CLOSE, PLAY, RESET, SKIP
from test_ambient import app_logs, hand_press, press
from test_apps import app_line, install, running
from charm import until

WASM = Path(__file__).resolve().parent / "build" / "pomodoro.wasm"
UP = 3


@pytest.fixture
def pomodoro(board):
    if not WASM.exists():
        pytest.skip("build it first: amulet app apps/pomodoro/pomodoro.c")
    board.ask(">wake", "@wake")
    install(board, WASM, "bench-focus", "Focus")
    # out_of_memory just after boot, until the heap settles
    until(lambda: app_line(board, ">app.run=bench-focus").get("ok"), 30, "the app starting", every=3)
    board.idle()
    yield board
    app_line(board, ">app.stop")


def test_a_focus_phase_ends_with_the_chime(pomodoro):
    board = pomodoro
    hand_press(board, UP)        # the bench's test mode: 25 s focus, 5 s breaks
    press(board, "talk")
    board.shot("pomodoro-running")
    def focus_ended(logs):   # the phase-end chime; a reminder chime may follow a second later
        return "Short Break" in logs and logs[:logs.index("Short Break") + 1][-3:] == ["start", "chime down", "Short Break"]

    until(lambda: focus_ended(app_logs(board)), 40, "the focus phase ending with the chime", every=1)
    board.ask(">wake", "@wake")
    board.idle()
    for action in (SKIP, RESET):   # each asks first
        board.ui(text=action).tap()
        board.ui(text=CHECK).tap()
    assert app_logs(board)[-2:] == ["skip", "reset"]


def test_leave_and_resume(pomodoro):
    board = pomodoro
    board.ui(text=RESET).tap()
    board.shot("pomodoro-confirm")
    board.ui(text=CLOSE).tap()
    board.ui(text=PLAY).tap()
    until(lambda: app_logs(board)[-1:] == ["start"], 5, "the timer starting")
    board.swipe("back")
    assert not running(board)
    board.send(">restart")
    board.expect(r"rst:0x[0-9a-f]+ ", 15)
    board.expect(r"hb t=\d+s setup=done", 90)
    board.ask(">wake", "@wake")
    assert app_line(board, ">app.run=bench-focus")["ok"]
    until(lambda: app_logs(board)[-1:] == ["restored"], 5, "the paused session coming back")
    board.shot("pomodoro-resume")
    press(board, "second")
    until(lambda: not running(board), 5, "the app closing")
