"""The passcode lock, set and used through the Gadgets UI as a finger would: Settings > Passcode, the keypad.

`pass`, `pass lock` and `pass clear` are the bench's words (muse_input.c); no word unlocks. Each test needs a board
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

pytestmark = pytest.mark.usb   # a lock ends the Wi-Fi session, and with it the way to clear the code


def pass_state(board) -> str:
    try:
        return board.ask(">pass", r"@pass (.+?)\r?\n", 2).group(1)
    except TimeoutError:   # a reply can get lost on the cable: asking changes nothing
        return board.ask(">pass", r"@pass (.+?)\r?\n").group(1)


def enter(board, digits: str):
    for d in digits:
        board.tap(f"pass.{d}")


def open_keypad(board):
    """A press on the locked face opens the keypad."""
    board.ask(">wake", "@wake")
    board.idle()
    assert pass_state(board).startswith("on locked")   # so the press lands on the locked face
    board.tap_screen()


@pytest.fixture
def no_passcode(board):
    if not pass_state(board).startswith("off"):
        pytest.skip("the board has a passcode: these tests would erase it")
    yield board
    if pass_state(board).startswith("on locked"):   # no command unlocks: wait out wrong codes, then type the right one
        until(lambda: "wait=0" in pass_state(board), FIRST_WAIT_S + 5, "the wait after wrong codes", every=2)
        board.ask(">wake", "@wake")
        try:
            enter(board, CODE)   # the keypad is back after a wait
        except AssertionError:
            open_keypad(board)
            enter(board, CODE)
    board.ask(">pass clear", "@pass off")


def set_code(board):
    board.open_settings()
    board.ui(text="Passcode").scroll_into_view().tap()
    board.ui(text="Set Passcode").tap()
    enter(board, CODE)
    enter(board, CODE)   # again, to confirm
    assert pass_state(board).startswith("on unlocked"), "the code wasn't set"


def test_sleep_locks_and_the_correct_code_unlocks(no_passcode):
    board = no_passcode
    sleep_s = board.status()["device"]["sleep"]
    if not sleep_s:
        pytest.skip("auto-sleep is off in Settings")
    set_code(board)
    if board.ui(text="After 5 Min").exists():
        pytest.skip("the owner's Lock choice: 5 minutes after the screen goes off")
    until(lambda: board.screen() == "asleep", sleep_s + SLEEP_MARGIN_S, "the screen sleeping", every=2)
    assert pass_state(board).startswith("on locked"), "still unlocked after the screen went off"
    open_keypad(board)
    enter(board, CODE)
    assert pass_state(board).startswith("on unlocked")


def test_unlocking_returns_to_the_app(no_passcode):
    board = no_passcode
    set_code(board)
    board.ask(">page=face", "page face")
    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    board.ask(">pass lock", "@pass on locked")
    open_keypad(board)
    enter(board, CODE)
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
    # The wait screen takes the keypad's place: no key to press until it ends.
    refused = board.ask(">tap=pass.1", r"tap a passcode key: (.+?)\r?\n").group(1)
    assert refused.startswith("not on the screen"), refused
