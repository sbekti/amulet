import pytest

from charm import until


def test_dim_sleep_and_wake(board, no_standby):
    settings = board.user_settings()
    timeout = settings["sleep"]
    if not timeout:
        pytest.skip("Automatic sleep is disabled")

    def ambient():
        return board.reply(">ambient", "ambient")

    def dimmed():
        state = ambient()
        return state["screen"] == "lit" and state["brightness"] == state["min"]

    if settings["brightness"] > ambient()["min"]:
        until(dimmed, timeout, "the face dimming before sleep", every=0.5)
        timeout = 7  # The longest dim interval.
    until(lambda: board.screen() == "asleep", timeout + 3, "the display turning off", every=1)
    board.ask(">key=aux", "key aux pressed")
    until(lambda: ambient()["brightness"] == settings["brightness"], 3, "brightness restored")
    assert board.screen() == "awake"


def test_standby_clock(board, no_standby):
    timeout = board.user_settings()["sleep"]
    if not timeout:
        pytest.skip("Automatic sleep is disabled")
    board.reply(">standby=2", "ambient")
    until(lambda: board.reply(">ambient", "ambient")["look"] == "clock", timeout + 3, "the standby clock", every=1)
    state = board.reply(">ambient", "ambient")
    assert state["screen"] == "dim" and state["brightness"] == state["clock"]
    board.ask(">key=aux", "key aux pressed")
    until(lambda: board.reply(">ambient", "ambient")["screen"] == "lit", 3, "the screen on")
