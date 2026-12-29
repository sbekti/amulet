#!/usr/bin/env python3
"""Frame rates of the UI's motion (amulet fps).
  fps.py PORT [--daily | --full]
Drives each scene through the charm's UI (charm.py: named gestures, taps by text) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene. For a swipe, read
large_fps (redraws of half the panel or more) and slow_gaps (intervals over 50 ms).
Compare the median of each direction's three flicks. first_large_ms and last_large_ms
measure from press to LVGL refresh completion, excluding final DMA and panel scanout.
Only --full installs temporary workloads from local builds.
"""
import argparse
from contextlib import ExitStack
import json
import sys
import time

from fixtures import ADD, BUILD, PLAY, inventory, temporary_app
from link import CONSOLE, Link
from charm import Charm

WORKLOADS = ("timer", "hello", "stopwatch", "chat", "dashboard", "ambient-probe", "ambient-lvgl")
FLICK_MS = 250   # a brisk flick


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("link", choices=CONSOLE)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--daily", action="store_true", help="use only installed apps (default)")
    mode.add_argument("--full", action="store_true", help="also install temporary workloads")
    args = parser.parse_args()
    workloads = (*WORKLOADS, "pomodoro") if args.full else ()
    missing = [key for key in workloads if not (BUILD / f"{key}.wasm").is_file()]
    if missing:
        sys.exit("Build the missing workloads with amulet app before benchmarking: " + ", ".join(missing))
    link = Link(args.link)
    charm = Charm(link.send, link.expect)

    def app(line):
        return charm.reply(line, "app")

    def expect_app(state, app_id=None):
        st = app(">app.status")["payload"]
        if st["state"] != state or (app_id and st.get("id") != app_id):
            raise RuntimeError(f"expected {state} {app_id or ''}, got {st}")

    def expect_page(name):
        page = charm.page()
        if page != name:
            raise RuntimeError(f"expected {name}, got {page}")

    def scene(name, action=None, window=0.0):
        """The frame meter over ACTION (which returns once the UI settles), then over WINDOW seconds more."""
        charm.reply(">fps", "fps")   # reading it clears it
        if action:
            action()
        time.sleep(window)
        report = charm.reply(">fps", "fps")
        print(json.dumps({"scene": name, **report}), flush=True)
        return report

    def scroll(name):
        w, h = charm.size
        low, high = h * 3 // 4, h // 4   # clear of the edges, which are the system's
        for _ in range(3):
            for direction, start, end in (("up", low, high), ("down", high, low)):
                report = scene(f"{name} {direction}", lambda: charm.press(w // 2, start, w // 2, end, FLICK_MS))
                if name == "apps":
                    expect_app("launcher")
                elif name == "app list":
                    expect_app("running", "worldclock")
                else:
                    expect_page("settings")
                if report["large_frames"] < 2 or report["last_large_ms"] >= 2900:
                    raise RuntimeError(f"{name} {direction}: missing or incomplete scroll")

    def stop():
        app(">app.stop")
        charm.idle()

    before = inventory(app)
    fixtures = ExitStack()
    try:
        charm.ask(">wake", "@wake")
        stop()
        charm.go("face")
        scene("idle face", window=3)
        for trial in range(3):
            charm.ask(">wake", "@wake")
            scene("apps open", lambda: charm.swipe("up", 200))
            expect_app("launcher")
            scene("apps close", lambda: charm.swipe("home", FLICK_MS))
            expect_app("idle")
            if trial == 0:
                app(">app.launcher")
                charm.idle()
                scroll("apps")
                stop()
                if "worldclock" in before:   # an app's own list, always as long: the regions' cities
                    app(">app.run=worldclock")
                    charm.idle()
                    expect_app("running", "worldclock")
                    add = next((e for e in (charm.ui(text="Add City"), charm.ui(text=ADD)) if e.exists()), None)   # its list, or its map
                    if add:   # it has room for another city
                        add.tap()
                        charm.ui(text="America").scroll_into_view().tap()
                        scroll("app list")
                    stop()
            charm.swipe("down", FLICK_MS)
            scene("settings open", charm.ui(name="quick.settings").tap)
            expect_page("settings")
            expect_app("idle")
            if trial == 0:
                scroll("settings")
            scene("page open", charm.ui(text="Bluetooth").tap)
            expect_page("settings/bluetooth")
            scene("page back", lambda: charm.swipe("back", FLICK_MS))
            expect_page("settings")
            scene("settings back", lambda: charm.swipe("back", FLICK_MS))
            expect_page("face")
            scene("quick open", lambda: charm.swipe("down", FLICK_MS))
            expect_page("quick")
            if trial == 0:
                scene("quick idle", window=2)
            scene("quick close", lambda: charm.swipe("up", FLICK_MS))
            expect_page("face")
            if "pomodoro" in before:
                app(">app.launcher")
                charm.idle()
                scene("pomodoro open", charm.ui(text="Pomodoro").tap, window=0.5)   # the screen is still while it loads
                expect_app("running", "pomodoro")
                scene("pomodoro back", lambda: charm.swipe("back", FLICK_MS))
                expect_app("launcher")
                stop()
                expect_app("idle")
        if not args.full:
            return
        print("Temporarily installing Focus and launcher workloads for the full benchmark", file=sys.stderr)
        with temporary_app(app, "bench-focus", "Focus", BUILD / "pomodoro.wasm"):
            app(">app.run=bench-focus")
            charm.idle()
            expect_app("running", "bench-focus")
            charm.ui(text=PLAY).tap()
            scene("pomodoro", window=3)
            stop()
        for key in WORKLOADS:
            fixtures.enter_context(temporary_app(app, f"bench-{key}", f"Bench {key}", BUILD / f"{key}.wasm"))
        charm.ask(">wake", "@wake")
        app(">app.launcher")
        charm.idle()
        expect_app("launcher")
        scroll("apps")
        stop()
        app(">app.run=bench-timer")
        charm.idle()
        expect_app("running", "bench-timer")
        charm.swipe("nudge")   # the minutes wheel: a time to count down
        charm.ui(text="Start").tap()
        scene("timer", window=2)
    finally:
        with fixtures:
            stop()
            charm.go("face")
        if inventory(app) != before:
            raise RuntimeError("app inventory changed during benchmark")


if __name__ == "__main__":
    main()
