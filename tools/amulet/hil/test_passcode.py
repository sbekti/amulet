"""The passcode lock, set and used through the Gadgets UI as a finger would: Settings > Passcode, the keypad.

`pass` and `pass lock` are the bench's words (muse_input.c); no word unlocks. Each test needs a board
without a passcode (it skips otherwise, never erasing one) and clears its own code after, pass or fail.
"""
import re
import time

import pytest

from charm import until
from fixtures import PLAY

CODE = "1234"
WRONG = "9999"
FREE_TRIES = 5        # MUSE_PASS_FREE_TRIES: wrong codes in a row before the first wait
FIRST_WAIT_S = 30     # WAITS_S in muse_passcode_core.c: the first wait after them
WRONG_DOTS_S = 0.6    # T_DOTS_MS: the keypad takes no keys while a wrong code's red dots show
SLEEP_MARGIN_S = 15
KEYPAD_S = 2          # for the keypad to open, or to take a whole code

pytestmark = pytest.mark.usb   # a lock ends the Wi-Fi session, and with it the way to clear the code


def pass_state(board) -> str:
    return board.ask(">pass", r"@pass (.+?)\r?\n").group(1)


def enter(board, digits: str):
    for d in digits:
        board.tap(f"pass.{d}")


def open_keypad(board):
    """A press on the locked face opens the keypad. After a wait it is there already."""
    board.ask(">wake", "@wake")
    board.idle()
    if board.page() == "passcode/locked":
        board.tap_screen()
    until(lambda: board.page() == "passcode/keypad", KEYPAD_S, "the keypad")


def unlock(board):
    open_keypad(board)
    enter(board, CODE)
    until(lambda: pass_state(board).startswith("on unlocked"), KEYPAD_S, "unlocking")


def turn_off(board):
    if pass_state(board).startswith("off"):   # the test failed before it set one
        return
    board.go("settings/passcode")
    board.tap("set.pass.switch")
    enter(board, CODE)
    until(lambda: pass_state(board).startswith("off"), KEYPAD_S, "the passcode off")
    board.go("face")


@pytest.fixture
def no_passcode(board):
    if not pass_state(board).startswith("off"):
        pytest.skip("the board has a passcode: these tests would erase it")
    yield board
    if pass_state(board).startswith("on locked"):   # no command unlocks: wait out wrong codes, then type the right one
        until(lambda: "wait=0" in pass_state(board), FIRST_WAIT_S + 5, "the wait after wrong codes", every=2)
        unlock(board)
    turn_off(board)


def set_code(board):
    board.open_settings()
    board.ui(text="Passcode").scroll_into_view().tap()
    board.ui(text="Set Passcode").tap()
    enter(board, CODE)
    enter(board, CODE)   # again, to confirm
    until(lambda: pass_state(board).startswith("on unlocked"), KEYPAD_S, "the code set")


def choose_lock(board, when: str):
    board.go("settings/passcode")
    board.ui(text="Lock").tap()
    board.ui(text=when).tap()
    board.go("face")


@pytest.fixture
def locks_at_screen_off(no_passcode):
    """With a code, and the owner's Lock choice put back afterwards."""
    board = no_passcode
    set_code(board)
    later = board.ui(text="After 5 Minutes").exists()
    try:
        if later:
            choose_lock(board, "Screen Off")
        yield board
    finally:
        if later:
            if pass_state(board).startswith("on locked"):
                unlock(board)
            board.ask(">wake", "@wake")   # a sleeping screen refuses pages
            board.idle()
            choose_lock(board, "After 5 Minutes")


def test_sleep_locks_and_the_correct_code_unlocks(locks_at_screen_off, no_standby):
    board = locks_at_screen_off
    sleep_s = board.status()["device"]["sleep"]
    if not sleep_s:
        pytest.skip("auto-sleep is off in Settings")
    until(lambda: board.screen() == "asleep", sleep_s + SLEEP_MARGIN_S, "the screen sleeping", every=2)
    assert pass_state(board).startswith("on locked"), "still unlocked after the screen went off"
    unlock(board)


def test_unlocking_before_the_screen_ever_slept(no_passcode):
    board = no_passcode
    board.restart()
    set_code(board)
    board.ask(">pass lock", "@pass on locked")
    unlock(board)


def test_unlocking_returns_to_the_app(no_passcode):
    board = no_passcode
    set_code(board)
    board.go("face")
    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    board.ask(">pass lock", "@pass on locked")
    unlock(board)
    board.ui(text=PLAY).wait()   # back, as it was
    board.swipe("home")


def test_wrong_codes_start_a_wait(no_passcode):
    board = no_passcode
    set_code(board)
    board.ask(">pass lock", "@pass on locked")
    open_keypad(board)
    for tries in range(1, FREE_TRIES + 1):
        enter(board, WRONG)
        until(lambda: re.search(rf"tries={tries}\b|wait=[1-9]", pass_state(board)), 5, f"wrong code {tries} counted")
        time.sleep(WRONG_DOTS_S)
    state = pass_state(board)
    assert state.startswith("on locked") and re.search(r"wait=[1-9]", state), state
    assert board.page() == "passcode/wait"   # in the keypad's place: no key to press until it ends
