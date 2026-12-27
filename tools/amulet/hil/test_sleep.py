"""The screen's own timing, what still works while it is dark, and the lock."""
import pytest

import passcode
from charm import until
from fixtures import PLAY
from ring import ring_asleep

SLEEP_MARGIN_S = 15
HELD_MS = 1000   # past the 0.5 s after which the right button is Muse's


def test_the_screen_dims_sleeps_and_wakes(board, no_standby):
    settings = board.user_settings()

    def ambient():
        return board.reply(">ambient", "ambient")

    timeout = settings["sleep"]
    if settings["brightness"] > ambient()["min"]:
        until(lambda: ambient()["screen"] == "lit" and ambient()["brightness"] == ambient()["min"], timeout, "it dimming", every=0.5)
    until(lambda: board.screen() == "asleep", timeout + 3, "it turning off", every=1)
    board.ask(">key=aux", "key aux pressed")
    until(lambda: ambient()["brightness"] == settings["brightness"], 3, "its brightness back")
    board.reply(">standby=2", "ambient")
    until(lambda: ambient()["look"] == "clock", timeout + 3, "the standby clock", every=1)
    until(lambda: (state := ambient())["screen"] == "dim" and state["brightness"] == state["clock"], 3, "its low brightness")
    board.ask(">key=aux", "key aux pressed")
    until(lambda: ambient()["screen"] == "lit", 3, "the screen on")


def test_an_alarm_rings_on_a_sleeping_muted_charm(board):
    ring_asleep(board)
    board.ask(">key=aux", "key aux pressed")   # any side button snoozes
    board.ui(text="Snooze").wait_gone()
    board.ui(name="home.timer").wait()


@pytest.mark.usb   # a lock ends the Wi-Fi session, and with it the way to clear the code
def test_sleep_locks_and_the_code_returns_to_the_app(board, no_standby, no_passcode):
    passcode.set_code(board)
    board.go("settings/passcode")
    later = board.ui(text="After 5 Minutes").exists()   # the owner's choice
    try:
        if later:
            passcode.choose_lock(board, "Screen Off")
        board.go("face")
        board.open_app("Pomodoro")
        until(lambda: board.screen() == "asleep", board.user_settings()["sleep"] + SLEEP_MARGIN_S, "it turning off", every=2)
        assert passcode.state(board).startswith("on locked")
        passcode.unlock(board)
        board.ui(text=PLAY).wait()   # back, as it was
    finally:
        if later:
            if passcode.state(board).startswith("on locked"):
                passcode.unlock(board)
            board.wake()
            passcode.choose_lock(board, "After 5 Minutes")


@pytest.mark.usb   # if Guest Mode let the charm lock, only the cable could still clear the code
def test_a_guest_cannot_talk_or_erase(board, no_passcode):
    def refused(title: str):
        board.ui(text=title).wait()
        board.ui(text="OK").tap()
        board.ui(text=title).wait_gone()

    passcode.set_code(board)
    board.swipe("down")
    board.ui(name="quick.lock").hold()
    until(lambda: board.ui(name="quick.lock").wait()["checked"], 5, "Guest Mode")
    try:
        board.open_app("Pomodoro")
        board.ask(f">key=talk,{HELD_MS}", "key talk released")
        refused("Muse Is Off")
        board.ui(text=PLAY).wait()   # it never heard the press
        board.go("settings/system")
        board.ui(text="Reset Options").tap()
        refused("Not Available")
        board.reply(">app.stop", "app")
        board.go("face")
        board.sleep()
        board.wake()
        assert passcode.state(board).startswith("on unlocked")
    finally:
        board.wake()
        passcode.end_guest_mode(board)
    board.go("settings/passcode")
    assert board.page() == "settings/passcode"
