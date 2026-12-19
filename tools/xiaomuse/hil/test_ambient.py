"""The always-on dim state (CONFIG_MUSE_AMBIENT): when the screen dims instead of going dark, and how.

Uses the probe app, tools/xiaomuse/hil/apps/ambient-probe.c (xm app tools/xiaomuse/hil/apps/ambient-probe.c):
it asks for the dim state and 100 % brightness on start; the talk button toggles that and the second button keep-awake; it logs
"screen N" for each EV_SCREEN and "button T" (T: when, in ms) for a click on its full-screen button.
"""
import json
import time
from pathlib import Path

import pytest

from test_apps import app_line, install, running

PROBE = Path(__file__).resolve().parent / "build" / "ambient-probe.wasm"
LVGL_PROBE = Path(__file__).resolve().parent / "build" / "ambient-lvgl.wasm"
SLEEP_S = 10
PAST_TIMEOUT_S = SLEEP_S + 3   # the input task checks the timeout about once a second
RENDER_S = 1.0
_installed = False


def ambient(board) -> dict:
    return json.loads(board.ask(">ambient", r"@ambient (\{.*\})\r?\n").group(1))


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
    assert PROBE.exists(), f"no {PROBE}: xm app tools/xiaomuse/hil/apps/ambient-probe.c"
    before = board.user_settings()["sleep"]
    global _installed
    if not _installed:   # this build's probe, once a session
        install(board, PROBE, "ambient-probe", "Probe")
        _installed = True
    board.ask(f">sleep={SLEEP_S}", rf"cmd sleep={SLEEP_S} -> ok")
    board.ask(">wake", "@wake")
    deadline = time.monotonic() + 30   # just after a boot, PSRAM is short of an app's budget for a while
    while (r := app_line(board, ">app.run=ambient-probe")).get("error", {}).get("code") == "out_of_memory" \
            and time.monotonic() < deadline:
        time.sleep(5)
    time.sleep(RENDER_S)
    assert running(board), r
    yield board
    app_line(board, ">app.stop")
    board.ask(">wake", "@wake")
    board.ask(f">sleep={before}", rf"cmd sleep={before} -> ok")


def test_opted_in_app_goes_dim(probe):
    time.sleep(PAST_TIMEOUT_S)
    a = ambient(probe)
    assert (a["screen"], a["look"]) == ("dim", "app")
    assert a["brightness"] == a["min"]   # though the probe asked for 100 %
    assert "screen 2" in app_logs(probe)


def test_opted_out_app_goes_dark(probe):
    press(probe, "talk")   # the probe's dim wish off
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["screen"] == "dark"


def test_opting_out_while_dim_lights_it(probe):
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["screen"] == "dim"
    hand_press(probe, 1)   # the talk button's press: the probe turns its dim wish off
    time.sleep(0.5)
    assert ambient(probe)["screen"] == "lit"


def test_waking_touch_presses_nothing(probe):
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["screen"] == "dim"
    before = clicks(probe)
    probe.press(240, 240)   # on the probe's full-screen button
    time.sleep(RENDER_S)
    assert ambient(probe)["screen"] == "lit"
    assert clicks(probe) == before, "the waking touch pressed the app's button"
    probe.press(240, 240)   # lit now: this one does reach it (the check above can fail)
    time.sleep(RENDER_S)
    assert clicks(probe) != before


def test_clock_over_a_keep_awake_app(probe):
    press(probe, "talk")     # no dim wish
    press(probe, "second")   # keep-awake on
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["look"] == "clock"
    probe.shot("ambient-clock")
    assert "screen 0" in app_logs(probe)   # covered: the app is told its screen is off


def clock_dim(probe):
    """The probe keeping the screen awake without asking for dim: the system clock at the timeout."""
    press(probe, "talk")     # no dim wish
    press(probe, "second")   # keep-awake on
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["look"] == "clock"


def test_lvgl_app_survives_dim(probe):
    app_line(probe, ">app.stop")
    install(probe, LVGL_PROBE, "ambient-lvgl", "Probe LVGL")
    app_line(probe, ">app.run=ambient-lvgl")
    time.sleep(RENDER_S)
    time.sleep(PAST_TIMEOUT_S)
    assert ambient(probe)["look"] == "app"
    time.sleep(RENDER_S)
    assert running(probe), "the LVGL app died going dim"
    assert "dim drawn" in app_logs(probe)


def test_dim_clock_ends_with_keep_awake(probe):
    clock_dim(probe)
    hand_press(probe, 2)   # the second button: keep-awake off
    time.sleep(3)
    assert ambient(probe)["screen"] == "dark"


def test_never_dims_home_until_never_ends(board):
    before = board.user_settings()["sleep"]
    board.ask(">sleep=0", r"cmd sleep=0 -> ok")
    board.ask(">wake", "@wake")
    board.go("face")
    try:
        time.sleep(63)   # "Never": a minute, then the home screen's idle look
        a = ambient(board)
        assert (a["screen"], a["look"]) == ("dim", "home")
        assert a["brightness"] == a["min"]
        board.shot("ambient-home")
        board.ask(f">sleep={SLEEP_S}", rf"cmd sleep={SLEEP_S} -> ok")   # the hold ends, as when unplugged
        time.sleep(3)
        assert ambient(board)["screen"] == "dark"
    finally:
        board.ask(">wake", "@wake")
        board.ask(f">sleep={before}", rf"cmd sleep={before} -> ok")
