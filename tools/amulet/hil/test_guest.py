"""Guest Mode as a friend meets it: nothing talks to Muse or harms the charm until the passcode ends it.

Unlike the passcode's own tests it never locks the charm, so it runs over Wi-Fi too. It needs a board without a passcode.
"""
from charm import until
from fixtures import PLAY
from test_passcode import CODE, KEYPAD_S, enter, no_passcode, pass_state, set_code  # noqa: F401 (a fixture)

HELD_MS = 1000   # past the 0.5 s after which the right button is Muse's


def refused(board, title: str):
    board.ui(text=title).wait()
    board.ui(text="Guest Mode is on.").wait()
    board.ui(text="OK").tap()
    board.ui(text=title).wait_gone()


def test_a_guest_looks_but_cannot_talk_or_erase(no_passcode):  # noqa: F811
    board = no_passcode
    set_code(board)
    board.go("face")
    board.swipe("down")
    board.ui(name="quick.lock").hold()
    board.ui(text="Guest Mode on. Tap to end").wait()
    board.go("face")

    board.ask(">key=talk", "key talk pressed")
    refused(board, "Muse Is Off")
    board.ui(name="home.call").tap()
    refused(board, "Muse Is Off")

    board.swipe("up")
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text=PLAY).wait()
    board.ask(f">key=talk,{HELD_MS}", "key talk released")
    refused(board, "Muse Is Off")
    board.ui(text=PLAY).wait()   # in view at once, and it never heard the press
    board.swipe("home")

    board.open_settings()
    board.ui(text="System").scroll_into_view().tap()
    board.ui(text="Reset Options").scroll_into_view().tap()
    refused(board, "Not Available")
    board.ui(text="Reset Options").wait()

    board.go("face")
    board.ask(">key=power", "key power pressed")
    until(lambda: board.screen() != "awake", 5, "the screen off")
    board.ask(">wake", "@wake")
    board.idle()
    assert pass_state(board).startswith("on unlocked")

    board.swipe("down")
    board.ui(name="quick.lock").tap()
    board.ui(text="End Guest Mode").wait()
    enter(board, CODE)
    board.ui(text="End Guest Mode").wait_gone(KEYPAD_S)
    assert pass_state(board).startswith("on unlocked"), "ending Guest Mode turned the passcode off"
    board.go("settings/passcode")
    assert board.page() == "settings/passcode"
    board.go("face")
