"""The board under test, for amulet e2e: the charm's console, with Developer on, as muse_input.c reads it."""
import json
import re
import sys
import time
from contextlib import contextmanager, suppress
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/amulet/bench"))

import passcode  # noqa: E402
from charm import Charm, until  # noqa: E402
from link import CACHE, CONSOLE, Link  # noqa: E402

LOGS = CACHE / "e2e/logs"
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")
APP_START_S = 5   # a large app takes most of a second
CRASH_S = 60      # to restart and to join Wi-Fi again
QUIET = 1         # percent. At 0, Sampler refuses to play


class Board(Charm):
    """The charm (charm.py) over the shared console, with the board's own reports."""

    ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset
    ids = {}   # each app's, by its name: a run installs none

    def __init__(self, link):
        super().__init__(link.send, link.expect)
        self.link = link

    def log_until(self, pattern: str, timeout: float) -> str:
        """The log read through the first line that matches PATTERN."""
        log = ""
        for line in self.link.lines(timeout):
            log += line + "\n"
            if re.search(pattern, line):
                return log
        raise TimeoutError(f"no {pattern!r} within {timeout} s")

    def status(self) -> dict:
        return self.reply(">status", "status")

    def user_settings(self) -> dict:
        device = self.status()["device"]
        return {k: device[k] for k in USER_SETTINGS}

    def screen(self) -> str:
        return self.ask(">wake?", r"screen (awake|asleep|dark)").group(1)

    def sleep(self):
        """The screen off, with the middle button."""
        self.ask(">key=power", "key power pressed")   # a dark screen on battery never says it's idle
        until(lambda: self.screen() != "awake", 5, "the screen off")

    def online(self) -> bool:
        device = self.status()["device"]
        return device["wifi"]["state"] == "connected" and device["link"]["state"] == "Online"

    def app(self) -> dict:
        """The app that runs, as {"state","app","frames","peak_kb"...}."""
        return self.reply(">app.status", "app")["payload"]

    def apps(self) -> list[dict]:
        return self.reply(">app.list", "app")["payload"]["apps"]

    def open_app(self, name: str):
        """Starts the app shown as NAME, or with that ID: the charm answers once it has. test_the_apps_list opens one with a finger."""
        if name not in self.ids:
            self.ids.update({key: app["id"] for app in self.apps() for key in (app["name"], app["id"])})
        if name not in self.ids:
            pytest.skip(f"{name} isn't installed")
        assert self.reply(f">app.run={self.ids[name]}", "app", APP_START_S)["ok"], name
        self.idle()

    def await_app(self, app: str):
        def loaded():
            lines = self.reply(">app.logs", "app")["payload"]["lines"]
            return self.app().get("app") == app and lines and " running: " in lines[-1]
        until(loaded, APP_START_S, f"{app} starting")
        self.idle()

    def close_app(self):
        """Home, with the middle button, once the app has gone."""
        self.ask(">key=power", "key power pressed")
        until(lambda: self.app()["state"] == "idle", APP_START_S, "the app closing")
        self.idle()

    def owners(self) -> dict:
        """What is the owner's, as the console's words set it. Asked all at once."""
        words = {">status": "status", ">ambient": "ambient", ">reduce_motion?": "reduce_motion", ">alarms?": "alarms", ">swipes?": "swipes"}
        self.send("\n".join(words))
        said = {tag: json.loads(self.expect(rf"@{tag} (\{{.*\}})", 5).group(1)) for tag in words.values()}   # in their order
        return ({k: said["status"]["device"][k] for k in USER_SETTINGS}
                | {"standby": said["ambient"]["standby"], "reduce_motion": said["reduce_motion"]["on"],
                   "alarms": ",".join(map(str, said["alarms"]["alarms"]))}
                | {f"swipe.{side}": opens for side, opens in said["swipes"].items()})

    def rest(self):
        """Awake on the face, with no app open."""
        self.reply(">app.stop", "app")   # first: a native app pauses the screen's words
        self.wake()                      # a screen that was asleep refuses pages for a moment
        self.go("face")

    def close_card(self):
        """The volume's card, if it shows: it would take the next press. By itself it goes after some seconds."""
        if self.ui(name="home.volume").exists():
            self.key("left")
            self.ui(name="home.volume").wait_gone()

    def restore(self, before: dict):
        now = self.owners()
        if now == before:
            return
        for word, value in before.items():
            if now[word] != value:
                self.send(f">{word}={int(value) if isinstance(value, bool) else value}")
                self.idle()
        self.close_card()
        after = self.owners()
        assert after == before, {word: (before[word], after[word]) for word in before if before[word] != after[word]}

    def keep_failure(self, path: Path):
        """The screen and what is on it, beside the test's log."""
        with suppress(Exception):   # the charm may not answer: the test's own error counts
            state = {"page": self.page(), "app": self.app(), "ui": self.query()}
            path.with_suffix(".json").write_text(json.dumps(state, indent=1, ensure_ascii=False))
            self.link.shot(path.with_suffix(".png"))

    def restart(self):
        self.send(">restart")
        self.await_restart()

    def await_restart(self):
        """The charm restarts: until its console answers again, with the screen on."""
        self.log_until(self.ROM_RESET, 15)
        until(self._answers, 30, "the console after the restart")
        self.idle()

    def _answers(self) -> bool:
        try:
            return bool(self.ask(">wake", "@wake", 1))
        except TimeoutError:
            return False

    def open_settings(self):
        self.swipe("down")
        self.ui(name="quick.settings").tap()
        self.ui(text="Wi-Fi").wait()


def pytest_addoption(parser):
    parser.addoption("--link", choices=CONSOLE, default="usb")


def pytest_collection_modifyitems(config, items):
    if config.getoption("link") == "wifi":
        for item in items:
            if item.get_closest_marker("usb"):
                item.add_marker(pytest.mark.skip(reason="needs the USB cable"))


@pytest.hookimpl(wrapper=True)
def pytest_runtest_makereport(item, call):
    report = yield
    if report.failed and call.when == "call" and "board" in item.funcargs:
        item.funcargs["board"].keep_failure(LOGS / item.name)
    if report.failed and "run" in item.funcargs and (crash := last_crash(item.config)) != item.funcargs["run"]["crash"]:
        item.session.shouldstop = f"the charm crashed: {crash}"   # what follows would only fail with it
    return report


@contextmanager
def connected(config):
    link = Link(config.getoption("link"))
    try:
        yield Board(link)
    finally:
        link.close()


def last_crash(config) -> str:
    """The guard's line about the last crash, with its count, once the charm answers. "" if there was none."""
    def answer():
        with suppress(OSError), connected(config) as board:
            board.send(">guard?\n>page?")
            return board.log_until(r"@page", 3)
    crash = re.search(r"last crash: (.*)", until(answer, CRASH_S, "the charm answering", every=2))
    return crash.group(1).strip() if crash else ""


@pytest.fixture(scope="session")
def run(request):
    """The settings of a run, quiet and without slides, and the crash before it. Afterwards the owner's are back."""
    with connected(request.config) as board:
        board.rest()
        owners = board.owners()
    settings = owners | {"volume": QUIET, "reduce_motion": True}
    try:
        with connected(request.config) as board:
            board.restore(settings)
        yield {"settings": settings, "crash": last_crash(request.config)}
    finally:
        with connected(request.config) as board:
            board.rest()
            board.ask(f">clock={int(time.time())}", "@clock set")   # an alarm's test may have ended halfway
            board.restore(owners)


@pytest.fixture
def link(request):
    """The console, and what the charm said during the test in LOGS."""
    LOGS.mkdir(parents=True, exist_ok=True)
    with open(LOGS / f"{request.node.name}.log", "wb", buffering=0) as log:
        link = Link(request.config.getoption("link"), log)
        yield link
        link.close()


@pytest.fixture
def board(link, run):
    """The charm on its face, awake, with no app open, and the run's settings, as each test leaves it to the next."""
    board = Board(link)
    try:
        yield board
    finally:
        board.rest()
        board.restore(run["settings"])


@pytest.fixture
def slides(board):
    """Screens slide in, as without Reduce Motion."""
    board.reply(">reduce_motion=0", "reduce_motion")


@pytest.fixture
def no_standby(board):
    """The screen turns off at its timeout, also on the charger."""
    if not board.user_settings()["sleep"]:
        pytest.skip("Automatic sleep is off")
    board.reply(">standby=0", "ambient")


@pytest.fixture
def no_passcode(board):
    """A charm without a passcode, and without one again afterwards. Never erases the owner's."""
    if not passcode.state(board).startswith("off"):
        pytest.skip("the charm has a passcode")
    yield
    passcode.turn_off(board)
