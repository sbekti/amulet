"""The Pomodoro app (apps/pomodoro, built and installed by `xm app apps/pomodoro/pomodoro.c`) and the speaker device."""
import time
from pathlib import Path

import pytest

from fixtures import SWIPE_RIGHT
from test_ambient import app_logs, hand_press, press
from test_apps import app_line, drag, install, running

WASM = Path(__file__).resolve().parent / "build" / "pomodoro.wasm"
UP = 3


@pytest.fixture
def pomodoro(board):
    if not WASM.exists():
        pytest.skip("build it first: xm app apps/pomodoro/pomodoro.c")
    board.ask(">wake", "@wake")
    install(board, WASM, "bench-focus", "Focus")
    deadline = time.monotonic() + 30   # out_of_memory just after boot: the heap settles
    while not app_line(board, ">app.run=bench-focus").get("ok"):
        assert time.monotonic() < deadline, "the app never started"
        time.sleep(3)
    time.sleep(0.5)
    yield board
    app_line(board, ">app.stop")


def test_a_focus_phase_ends_with_the_chime(pomodoro):
    board = pomodoro
    hand_press(board, UP)        # the bench's test mode: 25 s focus, 5 s breaks
    press(board, "talk")
    time.sleep(2)
    board.shot("pomodoro-running")
    time.sleep(26)
    assert app_logs(board)[-4:] == ["start", "chime down", "Short break", "chime down"]
    board.ask(">wake", "@wake")
    time.sleep(0.5)
    for action in ("Skip", "Reset"):   # each asks first; the confirming button takes the action's name
        board.press_text(action)
        board.press_text(action)
    assert app_logs(board)[-2:] == ["skip", "reset"]


def test_leave_and_resume(pomodoro):
    board = pomodoro
    board.press_text("Reset")
    board.shot("pomodoro-confirm")
    board.press_text("Cancel")
    board.press_text("Start")
    time.sleep(2)
    assert app_logs(board)[-1] == "start"
    drag(board, *SWIPE_RIGHT)
    assert not running(board)
    board.send(">restart")
    board.expect(r"rst:0x[0-9a-f]+ ", 15)
    board.expect(r"hb t=\d+s setup=done", 90)
    board.ask(">wake", "@wake")
    assert app_line(board, ">app.run=bench-focus")["ok"]
    time.sleep(1)
    assert app_logs(board)[-1] == "restored"
    board.shot("pomodoro-resume")
    press(board, "second")
    time.sleep(1)
    assert not running(board)
