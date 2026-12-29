"""Apps on the charm itself: as WebAssembly, in the memory it has, with its buttons. Their screens are the simulator's."""
import time

import pytest

from charm import until
from fixtures import PAUSE, PLAY

DOWNLOAD_S = 35   # muse_apps_online.c gives a download 30 s
APART = {"spectrum": "restarts the charm", "doom": "draws without LVGL"}   # each has a test of its own
HELD_MS = 1000    # past the 0.5 s after which the right button is Muse's
WATCH_S = 1
DOOM_S = 4
SLACK = 4096      # Wi-Fi's and Bluetooth's buffers come and go


def test_every_app_starts_and_closes(board):
    """The simulator runs the apps' C code. Only here a missing call or too little memory shows."""
    apps = [app for app in board.apps() if app["id"] not in APART]
    if not apps:
        pytest.skip("No app is installed")
    for app in apps:
        board.open_app(app["id"])   # two can have the same name
        status = board.app()
        assert (status["state"], status["id"]) == ("running", app["id"])
        board.close_app()
        last = board.app()["last_exit"]
        assert last["reason"] == "user", (app["id"], last)


def test_a_timer_goes_on_at_home(board):
    board.open_app("Pomodoro")
    board.key("right")
    board.ui(text=PAUSE).wait()
    board.key("left")
    board.ui(name="home.timer").tap()
    board.await_app("pomodoro")   # until it runs, the button is Muse's
    board.key("right")
    board.ui(text=PLAY).wait()
    board.key("left")
    board.ui(name="home.timer").wait_gone()


def test_the_app_store_has_the_published_apps(board):
    board.swipe("up")
    board.ui(text="App Store").tap()
    board.ui(text="Pomodoro").scroll_into_view(DOWNLOAD_S).tap()
    installed = any(app["id"] == "pomodoro" for app in board.apps())
    board.ui(text="Open" if installed else "Install").scroll_into_view()   # whether or not it has an update


def test_bounce_keeps_its_controls_and_pauses_under_the_rest(board):
    """It draws its own menus, so frames tell what stops a level: they are drawn only while one plays. It goes on with the
    game that is saved, so the ball only jumps: a roll could cost the player's last life."""
    def plays():
        before, end = board.app()["frames"], time.monotonic() + WATCH_S
        while not (drew := board.app()["frames"] > before + 5) and time.monotonic() < end:   # a pause draws one more
            pass
        return drew

    def press(key):   # a game that plays is never idle
        board.ask(f">key={key}", f"key {key} (pressed|released)")

    board.open_app("Bounce")
    press("talk")
    assert plays()
    board.ask(f">key=talk,{HELD_MS}", "key talk released")   # the level's, not Muse's
    board.swipe("home", settle=False)                        # and this
    assert plays()
    press("aux")
    assert not plays()
    press("talk")
    assert plays()
    board.swipe("down")                                      # Quick Settings, over the pause
    assert board.page() == "quick" and not plays()


def test_doom_gives_its_memory_back(board):
    """LVGL is paused while it runs, so the console's words for the screen don't answer. Needs Doom opened once before."""
    def free():
        internal = board.ask(">tasks", r"@heap internal (\d+) ")
        return int(internal.group(1)), int(board.expect(r"@heap psram (\d+) ", 5).group(1))

    def play():
        board.reply(">app.run=doom", "app")
        time.sleep(DOOM_S)
        for _ in range(4):
            board.ask(">key=talk,120", "key talk released")   # the menu and its first choices, or shots
        board.ask(">key=power,hold", "key power,hold pressed")
        board.expect(r"native: \d+ flash writes while it ran", 5)
        until(lambda: board.page() == "face", 5, "Home")

    if "doom" not in {app["id"] for app in board.apps()}:
        pytest.skip("Doom isn't installed")
    play()
    before = free()
    play()
    until(lambda: all(now > was - SLACK for now, was in zip(free(), before)), 5, "the memory Doom had")
