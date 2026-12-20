#!/usr/bin/env python3
"""Frame rates of the UI's motion, on the bench host (xm fps).
  fps.py PORT [--daily | --full]
Drives each scene with bench words (press= drags, page=, app.run=) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene. For a swipe, read
large_fps (redraws of half the panel or more) and slow_gaps (intervals over 50 ms).
Compare the median of each direction's three flicks. first_large_ms and last_large_ms
measure from press to LVGL refresh completion, excluding final DMA and panel scanout.
Uses the local HIL builds for temporary workloads. Leave the everyday Pomodoro checkpoint alone.
"""
import argparse
from contextlib import ExitStack
import json
import re
import sys
import termios
import time

import serial

from fixtures import BUILD, PLAY, SWIPE_DOWN, SWIPE_RIGHT, SWIPE_UP, find, inventory, scroll_to, temporary_app

WORKLOADS = ("timer", "hello", "stopwatch", "chat", "dashboard", "ambient-probe", "ambient-lvgl")
DRAG_MS = 250   # a brisk flick
TIMER_PICKER = (240, 268, 240, 190)   # a drag on the Timer example's minutes wheel: a time to count down


def stroke(points, ms):
    """A press= line for a stroke (x1, y1, x2, y2) taking ms."""
    return ">press={},{},{},{},{}".format(*points, ms)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--daily", action="store_true", help="use only installed apps")
    mode.add_argument("--full", action="store_true", help="also install temporary workloads (default)")
    args = parser.parse_args()
    workloads = () if args.daily else (*WORKLOADS, "pomodoro")
    missing = [key for key in workloads if not (BUILD / f"{key}.wasm").is_file()]
    if missing:
        sys.exit("Build the missing workloads with xm app before benchmarking: " + ", ".join(missing))
    s = serial.Serial(args.port, 115200, timeout=0.05)
    attrs = termios.tcgetattr(s.fd)   # as console.py: closing mustn't reset the chip
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(s.fd, termios.TCSANOW, attrs)

    def ask(line, tag=None, wait=0.0):
        """Return the tagged reply as JSON or a page name, or read for wait seconds."""
        s.reset_input_buffer()
        s.write(line.encode() + b"\n")
        buf, end = b"", time.monotonic() + (3 if tag else wait)
        while time.monotonic() < end:
            buf += s.read(4096)
            if tag == b"page":
                page = re.search(rb"@page (\S+)\r?\n", buf)
                if page:
                    return page.group(1).decode()
                continue
            m = tag and re.search(rb"@" + tag + rb" (\{.*\})\r?\n", buf)
            if m:
                return json.loads(m.group(1))
        if tag:
            raise TimeoutError(f"no @{tag.decode()} reply to {line}")
        return None

    def expect_app(state, app=None):
        st = ask(">app.status", b"app")["payload"]
        if st["state"] != state or (app and st.get("id") != app):
            raise RuntimeError(f"expected {state} {app or ''}, got {st}")

    def locate(text):
        return find(lambda line: ask(line, b"find"), text)

    def on_screen(text):
        at = locate(text)
        if not at:
            raise RuntimeError(f"{text!r} isn't on the screen")
        return at

    def expect_page(name):
        page = ask(">page?", b"page")
        if page != name:
            raise RuntimeError(f"expected {name}, got {page}")

    def scene(name, motion=None, settle=1.5):
        try:
            ask(">fps", b"fps")
        except TimeoutError:
            # Only a reset is safe to repeat. Reading the result clears it.
            ask(">fps", b"fps")
        if motion:
            ask(motion)
        time.sleep(settle)
        report = ask(">fps", b"fps")
        print(json.dumps({"scene": name, **report}), flush=True)
        return report

    def scroll(name):
        for _ in range(3):
            for direction, points in (("up", SWIPE_UP), ("down", SWIPE_DOWN)):
                report = scene(f"{name} {direction}", stroke(points, DRAG_MS), settle=3)
                if name == "apps":
                    expect_app("launcher")
                else:
                    expect_page("settings")
                if report["large_frames"] < 2 or report["last_large_ms"] >= 2900:
                    raise RuntimeError(f"{name} {direction}: missing or incomplete scroll")

    def app(line):
        return ask(line, b"app")

    before = inventory(app)
    fixtures = ExitStack()
    try:
        ask(">wake", wait=1)
        ask(">app.stop", wait=1)
        ask(">page=face", wait=1)
        scene("idle face", settle=3)
        for trial in range(3):
            ask(">wake", wait=0.2)
            scene("apps list open", stroke(SWIPE_UP, 200))
            expect_app("launcher")
            scene("apps list close", stroke(SWIPE_DOWN, 250))
            expect_app("idle")
            ask(">app.launcher", wait=1)
            expect_app("launcher")
            x, y = scroll_to(locate, lambda: ask(stroke(SWIPE_UP, DRAG_MS), wait=1.5), "Settings")
            scene("settings open", f">press={x},{y}")
            expect_page("settings")
            expect_app("idle")
            if trial == 0:
                scroll("settings")
            x, y = on_screen("Bluetooth")
            scene("page open", f">press={x},{y}")
            expect_page("settings/bluetooth")
            scene("page back", stroke(SWIPE_RIGHT, 250))
            expect_page("settings")
            scene("settings back", stroke(SWIPE_RIGHT, 250))
            expect_page("face")
            scene("quick open", stroke(SWIPE_DOWN, 250))
            expect_page("quick")
            if trial == 0:
                scene("quick idle", settle=2)
            scene("quick close", stroke(SWIPE_UP, 250))
            expect_page("face")
            ask(">app.launcher", wait=0.6)
            x, y = on_screen("Pomodoro")
            scene("pomodoro open", f">press={x},{y}")
            expect_app("running", "pomodoro")
            scene("pomodoro back", stroke(SWIPE_RIGHT, DRAG_MS))
            expect_app("launcher")
            ask(">app.stop", wait=0.6)
            expect_app("idle")
        if args.daily:
            return
        print("Temporarily installing Focus and launcher workloads for the full benchmark", file=sys.stderr)
        with temporary_app(app, "bench-focus", "Focus", BUILD / "pomodoro.wasm"):
            ask(">app.run=bench-focus", wait=2)
            expect_app("running", "bench-focus")
            x, y = on_screen(PLAY)
            ask(f">press={x},{y}", wait=0.5)
            scene("pomodoro", settle=3)
            ask(">app.stop", wait=1)
        for key in WORKLOADS:
            fixtures.enter_context(temporary_app(app, key, key.title(), BUILD / f"{key}.wasm"))
        ask(">wake", wait=1)
        ask(">app.launcher", wait=1)
        expect_app("launcher")
        scroll("apps")
        ask(">app.stop", wait=1)
        ask(">app.run=timer", wait=1)
        expect_app("running", "timer")
        ask(stroke(TIMER_PICKER, 300), wait=1)
        x, y = on_screen("Start")
        ask(f">press={x},{y}", wait=0.7)
        scene("timer", settle=2)
    finally:
        with fixtures:
            ask(">app.stop", wait=1)
            ask(">page=face", wait=0.3)
        if inventory(app) != before:
            raise RuntimeError("app inventory changed during benchmark")


if __name__ == "__main__":
    main()
