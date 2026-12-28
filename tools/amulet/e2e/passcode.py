"""The passcode as a finger uses it: Settings > Passcode, and the keypad. `>pass` only reports, and `>pass lock` locks."""
from charm import until

CODE = "1234"
KEYPAD_S = 2          # for the keypad to open, or to take a whole code


def state(board) -> str:
    return board.ask(">pass", r"@pass (.+?)\r?\n").group(1)


def enter(board, digits: str = CODE):
    for d in digits:
        board.tap(f"pass.{d}")


def set_code(board):
    assert board.size   # known from here on: a locked charm says nothing of its screen
    board.go("settings/passcode")
    board.ui(text="Set Passcode").tap()
    enter(board)
    enter(board)   # again, to confirm
    until(lambda: state(board).startswith("on unlocked"), KEYPAD_S, "the code set")
    board.go("face")


def unlock(board):
    board.wake()
    if board.page() == "passcode/locked":
        board.tap_screen()
    until(lambda: board.page() == "passcode/keypad", KEYPAD_S, "the keypad")
    enter(board)
    until(lambda: state(board).startswith("on unlocked"), KEYPAD_S, "unlocking")


def choose_lock(board, when: str):
    board.go("settings/passcode")
    board.ui(text="Lock").tap()
    board.ui(text=when).tap()
    board.go("face")


def end_guest_mode(board):
    board.go("face")
    board.swipe("down")
    board.ui(name="quick.lock").tap()
    board.ui(text="End Guest Mode").wait()
    enter(board)
    board.ui(text="End Guest Mode").wait_gone()


def turn_off(board):
    if state(board).startswith("on locked"):
        unlock(board)
    if state(board).startswith("off"):   # the test failed before it set one
        return
    board.wake()
    board.go("settings/passcode")
    board.tap("set.pass.switch")
    enter(board)
    until(lambda: state(board).startswith("off"), KEYPAD_S, "the passcode off")
    board.go("face")
