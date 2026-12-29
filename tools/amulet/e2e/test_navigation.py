"""Ways around the charm that only a real finger, button or sensor shows. What each page has on it is the simulator's."""
import json
import time

import pytest

from charm import until
from fixtures import BLUETOOTH_ON, PAUSE, PLAY

RADIO_S = 10
ONLINE_S = 90
REST_S = 0.5   # REST_MS in muse_apps_grid.c: sooner than that, a drag down is another flick through the grid
EDGE_DOWN = {0: (0, 1000, 0), 1: (-1000, 0, 0), 2: (0, -1000, 0), 3: (1000, 0, 0)}
TILT_S = 0.6   # past MUSE_ORIENT_HOLD_MS, at the input task's 100 ms polls


def test_the_flashlight(board):
    def brightness():
        return board.reply(">ambient", "ambient")["brightness"]

    setting, light = brightness(), board.ui(name="flashlight")
    board.swipe("down")
    board.ui(name="quick.flashlight").tap()
    for percent in (100, 10, 50):
        board.tap_screen()
        until(lambda: brightness() == percent, 3, f"{percent} %")
    for name, percent in (("Red", 10), ("SOS", 100), ("White", 50)):
        board.key("right")
        board.ui(text=name).wait()
        assert brightness() == percent
    board.key("middle")   # only the light goes
    light.wait_gone()
    until(lambda: brightness() == setting, 3, "the setting's brightness")
    assert board.page() == "quick"
    board.ask(">timing.flashlight=12", "timing")
    try:
        board.ui(name="quick.flashlight").tap()
        until(lambda: brightness() == 12, 5, "the warning")
        light.wait_gone(15)   # by itself
    finally:
        board.ask(">timing.reset", "timing")
    board.wake()
    board.go("face")


def test_the_side_buttons(board):
    board.open_settings()
    board.ui(text="Sound").tap()
    assert board.page() == "settings/sound"
    board.key("left")
    until(lambda: board.page() == "settings", 3, "Settings")
    board.key("middle")
    until(lambda: board.page() == "face", 3, "Home")
    board.swipe("down")
    board.ui(name="quick.power").tap()
    board.ui(text="Power Off").wait()
    board.key("left")   # only the menu goes
    board.ui(text="Power Off").wait_gone()
    assert board.page() == "quick"
    board.key("left")
    until(lambda: board.page() == "face", 3, "Home")
    board.sleep()
    board.ask(">key=power", "key power pressed")
    until(lambda: board.screen() == "awake", 3, "the screen on")


def test_taps_and_buttons_while_screens_slide(board, slides):
    board.open_settings()
    board.ui(text="Sound").tap()
    board.key("left")
    board.ui(text="Sound").wait()
    board.key("middle")
    assert board.page() == "face"


def test_quick_settings_and_settings_over_an_app(board):
    board.open_app("Pomodoro")
    board.ui(text=PLAY).tap()
    board.ui(text=PAUSE).wait()
    board.open_settings()
    board.swipe("back")
    assert board.page() == "face" and board.app()["app"] == "pomodoro"
    board.swipe("down")
    board.swipe("home")          # up closes Quick Settings, not the app
    assert board.page() == "face" and board.app()["app"] == "pomodoro"
    board.ui(text=PAUSE).tap()   # the app has the touch again
    board.ui(text=PLAY).wait()
    board.close_app()


def test_a_tap_and_a_hold_on_homes_speaker(board):
    speaker, card = board.ui(name="home.speaker"), board.ui(name="home.volume")
    before = board.user_settings()["speaker"]
    for on in (not before, before):
        speaker.tap()              # the slider, muted or not
        card.wait()
        board.close_card()
        speaker.hold()
        assert not card.exists() and board.user_settings()["speaker"] == on


def test_a_tap_and_a_hold_in_quick_settings(board):
    speaker, bluetooth = board.ui(name="quick.speaker"), board.ui(name="quick.bluetooth")
    before = board.user_settings()["speaker"]
    board.swipe("down")
    speaker.tap()
    assert board.user_settings()["speaker"] != before
    speaker.tap()
    speaker.hold()                             # not a tap: the slider's card, which closes by itself
    board.ui(name="home.volume").wait()
    board.ui(name="home.volume").wait_gone()
    assert board.page() == "quick" and board.user_settings()["speaker"] == before
    icon = bluetooth.wait()["text"]
    try:
        for radio in ("off", "on") if icon == BLUETOOTH_ON else ("on", "off"):   # the radio itself, not only the button
            board.ask(">ui.tap=name=quick.bluetooth", f"link.ble: radio {radio}", RADIO_S)
            board.idle()
    finally:
        if bluetooth.wait()["text"] != icon:
            bluetooth.tap()
    bluetooth.hold()
    assert board.page() == "settings/bluetooth"


def test_the_keyboard(board):
    board.go("settings/wifi")
    board.ui(text="Add Network").tap()
    for key in ("ABC", "A", "b", "1#", "2", " "):   # one capital, and letters again after a symbol and a space
        board.ui(text=key).tap()
    board.ui(text="c").hold()                        # once, however long
    board.ui(text="Ab2 c").wait()
    board.set("")
    board.ui(text="Ab2 c").wait_gone()


def test_the_apps_list(board):
    apps = board.apps()
    if not apps:
        pytest.skip("No app is installed")
    first = board.ui(text=apps[0]["name"])
    board.swipe("up")
    top = first.wait()["y"]
    board.ui(text="Activity").drag_into_view().tap()   # with a finger all the way
    board.ui(text="CPU 1").wait()
    board.ui(text="-").wait_gone()                     # each core's share, from the second reading on
    place = board.ui(text="App Store")
    board.swipe("back")
    at = place.wait()["y"]
    board.swipe("down")
    board.swipe("back")
    assert place.wait()["y"] == at                     # where it was
    first.scroll_into_view()
    if first.wait()["y"] != top:                       # scrolled by a finger, it's a flick through the list for a moment
        board.scroll("down")
    time.sleep(REST_S)
    board.swipe("pull")
    first.wait_gone()


def test_a_swipe_on_home_opens_what_was_chosen(board):
    if not any(app["id"] == "pomodoro" for app in board.apps()):
        pytest.skip("Pomodoro isn't installed")
    board.reply(">swipe.left=", "swipes")
    board.swipe("up")
    board.ui(text="Pomodoro").hold()
    board.ui(text="Home Swipe Left").tap()
    board.swipe("home")
    board.swipe("next")
    board.await_app("pomodoro")
    board.swipe("back")
    assert board.page() == "face" and board.app()["state"] == "idle"


@pytest.fixture
def rotation(board):
    """How the screen is turned, put back afterwards."""
    def now() -> dict:
        return json.loads(board.ask(">motion", r"@motion\.rotate (\{.*\})\r?\n").group(1))

    def choose(row: str):
        board.go("settings/display")
        board.tap("set.rotation")
        board.tap(f"set.rot.{row}")

    before = now()
    now.choose = choose
    yield now
    tilt(board, 0, 0, 1000)   # face up: a face-down tilt muted the sound (Flip to Mute) until the charm turns over
    until(lambda: '"quiet":false' in board.ask(">motion", r"@motion \{.*\}\r?\n").group(0), 5, "the sound back")
    choose(str(before["turn"]))
    if before["auto"]:
        tilt(board, *EDGE_DOWN[before["turn"]])  # replace the last injected tilt before enabling Auto
        board.tap("set.rot.auto")
    assert now() == before


def tilt(board, x: int, y: int, z: int):
    """`motion.accel=X,Y,Z` (muse_input.c) stands in for the sensor for 3 s, in the screen's upright frame."""
    board.ask(f">motion.accel={x},{y},{z}", r"@motion\.accel ")
    time.sleep(TILT_S)


def test_the_screen_turns_with_the_charm(board, rotation):
    rotation.choose("auto")
    tilt(board, *EDGE_DOWN[1])
    assert rotation() == {"auto": True, "turn": 1}
    tilt(board, 0, 0, 1000)     # flat on a table, it stays
    assert rotation() == {"auto": True, "turn": 1}
    board.tap("set.rot.2")      # and a tap lands on a turned screen
    tilt(board, *EDGE_DOWN[0])
    assert rotation() == {"auto": False, "turn": 2}


@pytest.mark.usb
def test_a_restart_keeps_the_turn(board, rotation):
    """The charm lies flat, where its sensor can't tell the turn."""
    rotation.choose("0")        # saved, and not what Auto turns to
    rotation.choose("auto")
    tilt(board, *EDGE_DOWN[1])
    board.restart()
    assert rotation() == {"auto": True, "turn": 1}
    until(board.online, ONLINE_S, "the charm online")   # joining would slow down the tests after this one
