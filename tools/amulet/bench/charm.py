"""The charm as tests and benchmarks drive it, by what is on its screen (muse_ui_query.h) rather than where.

Charm works over link.Link, in amulet hil and in fps.py. Every action
waits for the UI to settle (>ui.idle) before it returns, so nothing sleeps for a guessed time:

    charm.ui(text="Sound").tap()
    charm.ui(name="quick.wifi").wait()["checked"]
    charm.ui(text="Add Network").tap()   # from anywhere in its list
    charm.set("Cafe")   # the text field on the screen
    charm.swipe("up")
"""
import json
import re
import time

IDLE_MS = 3000
TAP_MS = 80   # MUSE_TOUCH_TAP_MS
SWIPE_MS = 300
HOLD_MS = 800   # LVGL calls it held from 400
SCROLL_MS = 600
LOOK_S = 12  # more than the charm looks for by itself (UI_WAIT_MS), twice for a tap: before it and after
KEYS = {"left": "aux", "middle": "power", "right": "talk,100"}


def until(condition, timeout: float, what: str, every: float = 0.25):
    """Polls condition() until it returns something true and returns that, or fails after timeout seconds: for a
    state the charm reaches on its own (a screen timeout, a chime), where nothing can be waited on directly."""
    end = time.monotonic() + timeout
    while not (result := condition()):
        assert time.monotonic() < end, f"{what}: not within {timeout} s"
        time.sleep(every)
    return result


class Charm:
    def __init__(self, send, expect):
        """send(line) writes a console line; expect(regex, timeout) returns the re.Match of the first log line
        matching regex, or raises TimeoutError."""
        self.send = send
        self.expect = expect
        self._size = None

    def ask(self, line: str, answer: str, timeout: float = 5) -> re.Match:
        self.send(line)
        return self.expect(answer, timeout)

    def reply(self, line: str, tag: str, timeout: float = 5) -> dict:
        """The JSON of LINE's "@TAG {...}" answer. The UI words share one slot with tap=: retry on @ui.busy."""
        for _ in range(20):
            m = self.ask(line, rf"@(?:{re.escape(tag)} (\{{.*\}})|ui\.busy)\r?\n", timeout)
            if m.group(1):
                return json.loads(m.group(1))
            time.sleep(0.02)
        raise TimeoutError(f"{line.split('=')[0]}: the UI stayed busy")   # what follows can be a password

    def idle(self, timeout_ms: int = IDLE_MS):
        """Returns once no animation that ends (a slide, a scroll) is running and nothing touches the screen."""
        r = self.reply(f">ui.idle={timeout_ms}", "ui.idle", timeout_ms / 1000 + 2)
        assert not r.get("timeout"), f"the UI didn't settle within {timeout_ms} ms"

    def query(self, selector: str = "", word: str = "ui?") -> list[dict]:
        r = self.reply(f">{word}{selector}", "ui", LOOK_S)
        self._size = (r["w"], r["h"])
        return r["items"]

    @property
    def size(self) -> tuple[int, int]:
        if not self._size:
            self.query("name=-")   # matches nothing; the reply carries the screen's size
        return self._size

    def ui(self, text: str | None = None, name: str | None = None) -> "Element":
        assert (text is None) != (name is None), "one of text= or name="
        return Element(self, f"text={text}" if text is not None else f"name={name}")

    def press(self, x1: int, y1: int, x2: int | None = None, y2: int | None = None, ms: int = TAP_MS,
              settle: bool = True):
        """A finger through the real touch path: a tap at (x1, y1), or a drag to (x2, y2) over ms. SETTLE: wait for the UI
        after it, which a charm that restarts can't answer."""
        line = f">press={x1},{y1}" if x2 is None else f">press={x1},{y1},{x2},{y2},{ms}"
        outcome = self.ask(line, r"press \d+ ms: (.+?)\r?\n").group(1)
        assert outcome.startswith("pressed"), f"{line}: {outcome}"
        if settle:
            self.idle()

    def swipe(self, direction: str, ms: int = SWIPE_MS, settle: bool = True):
        """A gesture by name: up across the whole screen, down from the top edge, back (from the left edge), next (left,
        to the page on the right), home (up from the bottom edge), pull (down from under the top bar: the apps list
        closes), or nudge (a short drag up the middle: a picker's wheel on by an option or two)."""
        w, h = self.size
        strokes = {
            "up": (w // 2, h * 3 // 4, w // 2, h // 4),
            "down": (w // 2, 10, w // 2, h * 3 // 4),
            "back": (w // 16, h // 3, w * 5 // 6, h // 3),
            "next": (w * 5 // 6, h // 3, w // 6, h // 3),
            "home": (w // 2, h - 10, w // 2, h * 5 // 8),
            "pull": (w // 2, h // 3, w // 2, h * 3 // 4),
            "nudge": (w // 2, h * 9 // 16, w // 2, h * 3 // 8),
        }
        self.press(*strokes[direction], ms=ms, settle=settle)

    def scroll(self, direction: str = "up"):
        """A slow drag by a third of the screen: a list moves on by about that much, with little fling, so
        nothing scrolls past unseen."""
        w, h = self.size
        y1, y2 = (h * 2 // 3, h // 3) if direction == "up" else (h // 3, h * 2 // 3)
        self.press(w // 2, y1, w // 2, y2, SCROLL_MS)

    def tap_screen(self):
        """A tap in the middle of the screen, on whatever fills it (the locked face, a full-screen app button)."""
        w, h = self.size
        self.press(w // 2, h // 2)

    def go(self, page: str):
        """page=face|settings|settings/<page>: there at once, as input for the menu's 30 s close."""
        self.ask(f">page={page}", rf"mg.bench: page {re.escape(page)}\r?\n")
        self.idle()

    def set(self, text: str):
        """The text of the field on the screen, all at once. "" clears it. A test of the keyboard taps its keys."""
        r = self.reply(f">ui.set={text}", "ui.set")
        assert r["ok"], f"set: {r['why']}"

    def wake(self):
        self.ask(">wake", "@wake")
        self.idle()

    def key(self, button: str):
        """A press of a side button: left (Back), middle (Home) or right (the screen's main action)."""
        self.ask(f">key={KEYS[button]}", f"key {KEYS[button]} pressed")
        self.idle()

    def page(self) -> str:
        """What shows: face, quick, settings, settings/<page>, or passcode/locked|keypad|wait|forgot."""
        return self.ask(">page?", r"@page (\S+)\r?\n").group(1)

    def tap(self, control: str):
        """An SDK-named control (tap= in muse_input.c: home.*, set.*, pass.*), as a finger."""
        what = "a passcode key" if control.startswith("pass.") else control   # mg.bench never names a key
        outcome = self.ask(f">tap={control}", rf"tap {re.escape(what)}: (.+?)\r?\n").group(1)
        assert not outcome.startswith(("not on", "screen asleep", "busy", "no touch")), f"tap {control}: {outcome}"
        self.idle()


class Element:
    """What a selector finds on the screen now: the topmost visible match, looked up afresh on every call."""

    def __init__(self, charm: Charm, selector: str):
        self.charm = charm
        self.selector = selector

    def __repr__(self):
        return f"ui({self.selector})"

    def find(self) -> list[dict]:
        return self.charm.query(self.selector)

    def exists(self) -> bool:
        return bool(self.find())

    def wait(self, timeout: float = 5) -> dict:
        """The first match, once one shows."""
        end = time.monotonic() + timeout
        while not (found := self.charm.query(self.selector, "ui.wait=")):
            assert time.monotonic() < end, f"{self} never showed"
        return found[0]

    def wait_gone(self, timeout: float = 5):
        end = time.monotonic() + timeout
        while self.charm.query(self.selector, "ui.gone="):
            assert time.monotonic() < end, f"{self} stayed on the screen"

    def tap(self):
        """A finger's tap, once it can arrive: the charm scrolls its list to it, and answers once the screen has settled,
        or says why a tap wouldn't reach it."""
        r = self.charm.reply(f">ui.tap={self.selector}", "ui.tap", LOOK_S)
        assert not r["why"], f"tap {self}: {r['why']}"

    def hold(self, ms: int = HOLD_MS):
        """A long press: an app's options."""
        at = self.scroll_into_view().wait()
        x, y = at["x"] + at["w"] // 2, at["y"] + at["h"] // 2
        self.charm.press(x, y, x, y, ms)

    def scroll_into_view(self, timeout: float = 5) -> "Element":
        """The charm scrolls its list to it, once it's there. tap() and hold() do so by themselves."""
        end = time.monotonic() + timeout
        while not self.charm.reply(f">ui.scroll={self.selector}", "ui.scroll")["ok"]:
            assert time.monotonic() < end, f"{self} isn't on the screen, nor in a list there"
            self.charm.idle()
        return self

    def drag_into_view(self, direction: str = "up", tries: int = 12) -> "Element":
        """The same with a finger, to test scrolling itself: a third of a screen at a time (up moves the list on) until this
        shows, and back the other way once the list stops moving."""
        seen = None
        for _ in range(tries):
            if self.exists():
                return self
            shown = [item["text"] for item in self.charm.query("")]
            if shown == seen:
                direction = "down" if direction == "up" else "up"
            seen = shown
            self.charm.scroll(direction)
        raise AssertionError(f"{self} never came on the screen")
