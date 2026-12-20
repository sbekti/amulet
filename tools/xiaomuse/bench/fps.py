#!/usr/bin/env python3
"""Frame rates of the UI's motion (xm fps).
  fps.py PORT [--daily | --full]
Drives each scene through the watch's UI (watch.py: named gestures, taps by text) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene. For a swipe, read
large_fps (redraws of half the panel or more) and slow_gaps (intervals over 50 ms).
Compare the median of each direction's three flicks. first_large_ms and last_large_ms
measure from press to LVGL refresh completion, excluding final DMA and panel scanout.
Uses the local HIL builds for temporary workloads. Leave the everyday Pomodoro checkpoint alone.
"""
import argparse
from contextlib import ExitStack
import json
import sys
import time

from fixtures import BUILD, PLAY, inventory, temporary_app
from link import Link
from watch import Watch

WORKLOADS = ("timer", "hello", "stopwatch", "chat", "dashboard", "ambient-probe", "ambient-lvgl")
FLICK_MS = 250   # a brisk flick


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="the bench server, bench://127.0.0.1:PORT")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--daily", action="store_true", help="use only installed apps")
    mode.add_argument("--full", action="store_true", help="also install temporary workloads (default)")
    args = parser.parse_args()
    workloads = () if args.daily else (*WORKLOADS, "pomodoro")
    missing = [key for key in workloads if not (BUILD / f"{key}.wasm").is_file()]
    if missing:
        sys.exit("Build the missing workloads with xm app before benchmarking: " + ", ".join(missing))
    link = Link(int(args.port.rpartition(":")[2]))
    watch = Watch(link.send, link.expect)

    def app(line):
        return watch.reply(line, "app")

    def expect_app(state, app_id=None):
        st = app(">app.status")["payload"]
        if st["state"] != state or (app_id and st.get("id") != app_id):
            raise RuntimeError(f"expected {state} {app_id or ''}, got {st}")

    def expect_page(name):
        page = watch.ask(">page?", r"@page (\S+)\r?\n").group(1)
        if page != name:
            raise RuntimeError(f"expected {name}, got {page}")

    def scene(name, action=None, window=0.0):
        """The frame meter over ACTION (which returns once the UI settles), then over WINDOW seconds more."""
        try:
            watch.reply(">fps", "fps")
        except TimeoutError:
            watch.reply(">fps", "fps")   # only a reset is safe to repeat: reading the result clears it
        if action:
            action()
        time.sleep(window)
        report = watch.reply(">fps", "fps")
        print(json.dumps({"scene": name, **report}), flush=True)
        return report

    def scroll(name):
        for _ in range(3):
            for direction in ("up", "down"):
                report = scene(f"{name} {direction}", lambda: watch.swipe(direction, FLICK_MS))
                if name == "apps":
                    expect_app("launcher")
                else:
                    expect_page("settings")
                if report["large_frames"] < 2 or report["last_large_ms"] >= 2900:
                    raise RuntimeError(f"{name} {direction}: missing or incomplete scroll")

    def stop():
        app(">app.stop")
        watch.idle()

    before = inventory(app)
    fixtures = ExitStack()
    try:
        watch.ask(">wake", "@wake")
        stop()
        watch.go("face")
        scene("idle face", window=3)
        for trial in range(3):
            watch.ask(">wake", "@wake")
            scene("apps list open", lambda: watch.swipe("up", 200))
            expect_app("launcher")
            scene("apps list close", lambda: watch.swipe("down", FLICK_MS))
            expect_app("idle")
            app(">app.launcher")
            watch.idle()
            expect_app("launcher")
            scene("settings open", watch.ui(text="Settings").scroll_into_view().tap)
            expect_page("settings")
            expect_app("idle")
            if trial == 0:
                scroll("settings")
            scene("page open", watch.ui(text="Bluetooth").tap)
            expect_page("settings/bluetooth")
            scene("page back", lambda: watch.swipe("back", FLICK_MS))
            expect_page("settings")
            scene("settings back", lambda: watch.swipe("back", FLICK_MS))
            expect_page("face")
            scene("quick open", lambda: watch.swipe("down", FLICK_MS))
            expect_page("quick")
            if trial == 0:
                scene("quick idle", window=2)
            scene("quick close", lambda: watch.swipe("up", FLICK_MS))
            expect_page("face")
            app(">app.launcher")
            watch.idle()
            scene("pomodoro open", watch.ui(text="Pomodoro").tap)
            expect_app("running", "pomodoro")
            scene("pomodoro back", lambda: watch.swipe("back", FLICK_MS))
            expect_app("launcher")
            stop()
            expect_app("idle")
        if args.daily:
            return
        print("Temporarily installing Focus and launcher workloads for the full benchmark", file=sys.stderr)
        with temporary_app(app, "bench-focus", "Focus", BUILD / "pomodoro.wasm"):
            app(">app.run=bench-focus")
            watch.idle()
            expect_app("running", "bench-focus")
            watch.ui(text=PLAY).tap()
            scene("pomodoro", window=3)
            stop()
        for key in WORKLOADS:
            fixtures.enter_context(temporary_app(app, key, key.title(), BUILD / f"{key}.wasm"))
        watch.ask(">wake", "@wake")
        app(">app.launcher")
        watch.idle()
        expect_app("launcher")
        scroll("apps")
        stop()
        app(">app.run=timer")
        watch.idle()
        expect_app("running", "timer")
        watch.swipe("nudge")   # the minutes wheel: a time to count down
        watch.ui(text="Start").tap()
        scene("timer", window=2)
    finally:
        with fixtures:
            stop()
            watch.go("face")
        if inventory(app) != before:
            raise RuntimeError("app inventory changed during benchmark")


if __name__ == "__main__":
    main()
