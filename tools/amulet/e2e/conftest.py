"""The board under test, for amulet e2e: the charm's console, with Developer on, as muse_input.c reads it."""
import json
import re
import sys
from contextlib import suppress
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/amulet/bench"))

import passcode  # noqa: E402
from charm import Charm, until  # noqa: E402
from link import CACHE, CONSOLE, Link  # noqa: E402

LOGS = CACHE / "e2e/logs"
HEARTBEAT = (r"hb t=\d+s .*?wifi=(\w+) ws=(\w+) raw=(\w+) .*?"
             r"int=(\d+)K/(\d+)K min=(\d+)K .*?dma=(\d+)K/(\d+)K")
USER_SETTINGS = ("volume", "speaker", "mic_gain", "brightness", "sleep")
APP_START_S = 5   # a large app takes most of a second
CARD_S = 10       # the volume card closes by itself
QUIET = 1         # percent. At 0, Sampler refuses to play


class Board(Charm):
    """The charm (charm.py) over the shared console, with the board's own reports."""

    ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset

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

    def heartbeat(self, timeout: float = 65) -> dict:   # every 5 s, or 60 s while unpaired
        m = self.expect(HEARTBEAT, timeout)
        link = dict(zip(("wifi", "ws", "raw"), m.groups()[:3]))
        heap = zip(("int_free", "int_largest", "int_min", "dma_free", "dma_largest"), m.groups()[3:])
        return link | {k: int(v) * 1024 for k, v in heap}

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
        """Starts the app shown as NAME, and returns once it has loaded. test_the_apps_list opens one with a finger."""
        app = next((app["id"] for app in self.apps() if app["name"] == name), None)
        if not app:
            pytest.skip(f"{name} isn't installed")
        self.reply(f">app.run={app}", "app")
        self.await_app(app)

    def await_app(self, app: str):
        def loaded():
            lines = self.reply(">app.logs", "app")["payload"]["lines"]
            return self.app().get("app") == app and lines and " running: " in lines[-1]
        until(loaded, APP_START_S, f"{app} starting")
        self.idle()

    def close_app(self):
        """Home, with the middle button, once the app has gone."""
        self.key("middle")
        until(lambda: self.app()["state"] == "idle", APP_START_S, "the app closing")
        self.idle()

    def owners(self) -> dict:
        """What is the owner's, as the console's words set it."""
        return (self.user_settings() | {"standby": self.reply(">ambient", "ambient")["standby"],
                                        "alarms": ",".join(map(str, self.reply(">alarms?", "alarms")["alarms"]))}
                | {f"swipe.{side}": opens for side, opens in self.reply(">swipes?", "swipes").items()})

    def restore(self, before: dict):
        now = self.owners()
        for word, value in before.items():
            if now[word] != value:
                self.send(f">{word}={int(value) if isinstance(value, bool) else value}")
                self.idle()
        self.ui(name="home.volume").wait_gone(CARD_S)   # the speaker's card would take the next test's first press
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
    return report


@pytest.fixture(scope="session", autouse=True)
def reduce_motion(request):
    """No slides during a run, but where a test asks for them (slides). Afterwards as the owner has it."""
    def switch(line: str) -> bool:
        link = Link(request.config.getoption("link"))
        try:
            return Charm(link.send, link.expect).reply(line, "reduce_motion")["on"]
        finally:
            link.close()
    was = switch(">reduce_motion?")
    try:
        switch(">reduce_motion=1")
        yield
    finally:
        switch(f">reduce_motion={int(was)}")


@pytest.fixture
def link(request):
    """The console, and what the charm said during the test in LOGS."""
    LOGS.mkdir(parents=True, exist_ok=True)
    with open(LOGS / f"{request.node.name}.log", "wb", buffering=0) as log:
        link = Link(request.config.getoption("link"), log)
        yield link
        link.close()


@pytest.fixture
def board(link):
    """The charm on its face, awake, with no app open. Afterwards everything of the owner's is as it was."""
    board = Board(link)
    board.wake()   # a screen that was asleep refuses pages for a moment
    board.reply(">app.stop", "app")
    board.go("face")
    before = board.owners()
    try:
        board.send(f">volume={QUIET}")
        board.idle()
        board.ui(name="home.volume").wait_gone(CARD_S)
        yield board
    finally:
        board.wake()
        board.reply(">app.stop", "app")
        board.go("face")
        board.restore(before)


@pytest.fixture
def slides(board):
    """Screens slide in, as without Reduce Motion."""
    board.reply(">reduce_motion=0", "reduce_motion")
    yield
    board.reply(">reduce_motion=1", "reduce_motion")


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
