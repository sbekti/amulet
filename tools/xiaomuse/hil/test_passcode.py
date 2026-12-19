"""The passcode lock, set and used through the Gadgets UI as a finger would: Settings > Passcode, the keypad.

`pass`, `pass lock` and `pass clear` are the bench's words (muse_input.c); no word unlocks. Each test needs a board
without a passcode (it skips otherwise, never erasing one) and clears its own code after, pass or fail.
"""
import re
import time

import pytest

from fixtures import CENTRE

CODE = "1234"
WRONG = "9999"
FREE_TRIES = 5        # MUSE_PASS_FREE_TRIES: wrong codes in a row before the first wait
RENDER_S = 1.0        # a page or keypad opened on the UI task's next frames
SLEEP_MARGIN_S = 15


def pass_state(board) -> str:
    return board.ask(">pass", r"@pass (.+?)\r?\n").group(1)


def enter(board, digits: str):
    for d in digits:
        board.tap(f"pass.{d}")
    time.sleep(RENDER_S)


def open_keypad(board):
    """A press on the locked face opens the keypad."""
    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    assert pass_state(board).startswith("on locked")   # so the press lands on the locked face
    board.press(*CENTRE)
    time.sleep(RENDER_S)


@pytest.fixture
def no_passcode(board):
    if not pass_state(board).startswith("off"):
        pytest.skip("the board has a passcode: these tests would erase it")
    yield board
    board.ask(">pass clear", "@pass off")


def set_code(board):
    board.ask(">wake", "@wake")
    board.go("settings/passcode")
    board.shot("passcode-settings")
    board.tap("set.pass.on")
    time.sleep(RENDER_S)
    enter(board, CODE)
    enter(board, CODE)   # again, to confirm
    assert pass_state(board).startswith("on unlocked"), "the code wasn't set"


def test_set_lock_and_unlock(no_passcode):
    board = no_passcode
    set_code(board)
    board.ask(">pass lock", "@pass on locked")
    board.go("face")
    board.shot("passcode-locked")
    open_keypad(board)
    enter(board, CODE)
    assert pass_state(board).startswith("on unlocked")


def test_screen_off_locks(no_passcode):
    board = no_passcode
    set_code(board)
    sleep_s = board.status()["device"]["sleep"]
    if not sleep_s:
        pytest.skip("auto-sleep is off in Settings")
    deadline = time.monotonic() + sleep_s + SLEEP_MARGIN_S
    while board.screen() != "asleep":
        assert time.monotonic() < deadline, "the screen never slept"
        time.sleep(2)
    assert pass_state(board).startswith("on locked"), "still unlocked after the screen went off"


def test_wrong_codes_start_a_wait(no_passcode):
    board = no_passcode
    set_code(board)
    board.ask(">pass lock", "@pass on locked")
    open_keypad(board)
    for _ in range(FREE_TRIES):
        enter(board, WRONG)
    state = pass_state(board)
    assert state.startswith("on locked") and re.search(r"wait=[1-9]", state), state
    # The wait screen takes the keypad's place: no key to press until it ends.
    refused = board.ask(">tap=pass.1", r"tap a passcode key: (.+?)\r?\n").group(1)
    assert refused.startswith("not on the screen"), refused
