"""The Pomodoro app (apps/pomodoro, built and installed by `xm app apps/pomodoro/pomodoro.c`) and the speaker device."""
import time
from pathlib import Path

import pytest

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
    for x in (330, 148):   # Skip, Reset: each needs confirmation
        board.press(x, 390)
        board.press(330, 288)
    assert app_logs(board)[-2:] == ["skip", "reset"]


def test_leave_and_resume(pomodoro):
    board = pomodoro
    board.press(148, 390)
    board.shot("pomodoro-confirm")
    board.press(148, 288)   # Cancel
    board.press(240, 282)
    time.sleep(2)
    assert app_logs(board)[-1] == "start"
    drag(board, 30, 160, 360, 160)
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
