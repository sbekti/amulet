"""The always-on dim state (CONFIG_MUSE_AMBIENT): when the screen dims instead of going dark, and how.

Uses the probe app, tools/amulet/hil/apps/ambient-probe.c (amulet app tools/amulet/hil/apps/ambient-probe.c):
it asks for the dim state and 100 % brightness on start; the talk button toggles that and the second button keep-awake; it logs
"screen N" for each EV_SCREEN and "button T" (T: when, in ms) for a click on its full-screen button.
"""
import json
from pathlib import Path

import pytest

from test_apps import app_line, install, running
from charm import until

PROBE = Path(__file__).resolve().parent / "build" / "ambient-probe.wasm"
LVGL_PROBE = Path(__file__).resolve().parent / "build" / "ambient-lvgl.wasm"
SLEEP_S = 10
PAST_TIMEOUT_S = SLEEP_S + 3   # the input task checks the timeout about once a second


def ambient(board) -> dict:
    return json.loads(board.ask(">ambient", r"@ambient (\{.*\})\r?\n").group(1))


def becomes(board, screen: str, timeout: float = PAST_TIMEOUT_S) -> dict:
    """The dim state once the screen is SCREEN (lit, dim or dark)."""
    return until(lambda: (a := ambient(board))["screen"] == screen and a, timeout, f"the screen going {screen}")


def app_logs(board) -> list[str]:
    result = app_line(board, ">app.logs")
    # Each line is "SECONDS MESSAGE": the messages.
    return [str(line).split(" ", 1)[-1] for line in result.get("payload", result).get("lines", [])]


def clicks(board) -> int:
    """When the probe's full-screen button was last clicked (its last "button T"), 0 if never: changes on a click."""
    times = [int(m.split()[1]) for m in app_logs(board) if m.startswith("button ")]
    return times[-1] if times else 0


def press(board, button: str):
    """The app's button, as the board's (it only wakes a dim screen)."""
    app_line(board, f">app.press={button},down")
    app_line(board, f">app.press={button},up")


def hand_press(board, button: int):
    """The app's button straight to the app, past the view: works while dim (EV_BUTTON, BTN_DOWN)."""
    app_line(board, f">app.event=2,{button},1")


@pytest.fixture
def probe(board):
    """The probe running with the screen's timeout at SLEEP_S, put back after."""
    assert PROBE.exists(), f"no {PROBE}: amulet app tools/amulet/hil/apps/ambient-probe.c"
    before = board.user_settings()["sleep"]
    install(board, PROBE, "ambient-probe", "Probe")
    board.ask(f">sleep={SLEEP_S}", rf"cmd sleep={SLEEP_S} -> ok")
    board.ask(">wake", "@wake")
    # just after a boot, PSRAM is short of an app's budget for a while
    until(lambda: app_line(board, ">app.run=ambient-probe").get("error", {}).get("code") != "out_of_memory",
          30, "memory for the probe", every=5)
    board.idle()
    assert running(board)
    yield board
    app_line(board, ">app.stop")
    board.ask(">wake", "@wake")
    board.ask(f">sleep={before}", rf"cmd sleep={before} -> ok")


def test_opted_in_app_goes_dim(probe):
    a = becomes(probe, "dim")
    assert a["look"] == "app"
    assert a["brightness"] == a["min"]   # though the probe asked for 100 %
    assert "screen 2" in app_logs(probe)


def test_opted_out_app_goes_dark(probe):
    press(probe, "talk")   # the probe's dim wish off
    becomes(probe, "dark")


def test_opting_out_while_dim_lights_it(probe):
    becomes(probe, "dim")
    hand_press(probe, 1)   # the talk button's press: the probe turns its dim wish off
    becomes(probe, "lit", 3)


def test_waking_touch_presses_nothing(probe):
    becomes(probe, "dim")
    before = clicks(probe)
    probe.tap_screen()   # on the probe's full-screen button
    assert ambient(probe)["screen"] == "lit"
    assert clicks(probe) == before, "the waking touch pressed the app's button"
    probe.tap_screen()   # lit now: this one does reach it (the check above can fail)
    until(lambda: clicks(probe) != before, 3, "the probe's button clicked")


def test_clock_over_a_keep_awake_app(probe):
    press(probe, "talk")     # no dim wish
    press(probe, "second")   # keep-awake on
    assert becomes(probe, "dim")["look"] == "clock"
    probe.shot("ambient-clock")
    assert "screen 0" in app_logs(probe)   # covered: the app is told its screen is off


def clock_dim(probe):
    """The probe keeping the screen awake without asking for dim: the system clock at the timeout."""
    press(probe, "talk")     # no dim wish
    press(probe, "second")   # keep-awake on
    assert becomes(probe, "dim")["look"] == "clock"


def test_lvgl_app_survives_dim(probe):
    app_line(probe, ">app.stop")
    install(probe, LVGL_PROBE, "ambient-lvgl", "Probe LVGL")
    app_line(probe, ">app.run=ambient-lvgl")
    assert becomes(probe, "dim")["look"] == "app"
    until(lambda: "dim drawn" in app_logs(probe), 3, "the LVGL app drawing its dim look")
    assert running(probe), "the LVGL app died going dim"


def test_dim_clock_ends_with_keep_awake(probe):
    clock_dim(probe)
    hand_press(probe, 2)   # the second button: keep-awake off
    becomes(probe, "dark", 3)


def test_never_dims_home_until_never_ends(board):
    before = board.user_settings()["sleep"]
    board.ask(">sleep=0", r"cmd sleep=0 -> ok")
    board.ask(">wake", "@wake")
    board.go("face")
    try:
        a = becomes(board, "dim", 63)   # "Never": a minute, then the home screen's idle look
        assert a["look"] == "home"
        until(lambda: (a := ambient(board))["brightness"] == a["min"], 3, "the dim look fading to its lowest")
        board.shot("ambient-home")
        board.ask(f">sleep={SLEEP_S}", rf"cmd sleep={SLEEP_S} -> ok")   # the hold ends, as when unplugged
        becomes(board, "dark", 3)
    finally:
        board.ask(">wake", "@wake")
        board.ask(f">sleep={before}", rf"cmd sleep={before} -> ok")
