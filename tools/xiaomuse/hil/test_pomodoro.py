"""The Pomodoro app (apps/pomodoro, built and installed by `xm app apps/pomodoro/pomodoro.c`) and the speaker device."""
import time
from pathlib import Path

import pytest

from test_ambient import app_logs, hand_press
from test_apps import app_line, install, running

WASM = Path(__file__).resolve().parent / "build" / "pomodoro.wasm"
PRIMARY, SECONDARY, UP = 1, 2, 3


@pytest.fixture
def pomodoro(board):
    if not WASM.exists():
        pytest.skip("build it first: xm app apps/pomodoro/pomodoro.c")
    board.ask(">wake", "@wake")
    install(board, WASM, "pomodoro", "Pomodoro")
    deadline = time.monotonic() + 30   # out_of_memory just after boot: the heap settles
    while not app_line(board, ">app.run=pomodoro").get("ok"):
        assert time.monotonic() < deadline, "the app never started"
        time.sleep(3)
    yield board
    app_line(board, ">app.stop")


def test_a_focus_phase_ends_with_the_chime(pomodoro):
    board = pomodoro
    hand_press(board, UP)        # the bench's test mode: 25 s focus, 5 s breaks
    hand_press(board, PRIMARY)   # start
    time.sleep(2)
    board.shot("pomodoro-running")
    time.sleep(26)
    hand_press(board, SECONDARY)          # skip the break
    app_line(board, ">app.event=2,1,3")   # KEY3 held: reset
    time.sleep(1)
    assert running(board)
    # The chime (the speaker device found), the break, the chime again "a minute" on (1 s in
    # test mode), then the skip and the reset; the app logs outlive a run, so only the end counts.
    assert app_logs(board)[-7:] == ["start", "chime down", "Short break", "chime down", "Focus", "skip", "reset"]
