#!/usr/bin/env python3
"""Frame rates of the UI's motion, on the bench host (xm fps).
  fps.py PORT
Drives each scene with bench words (press= drags, page=, app.run=) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene. For a swipe, read
large_fps (redraws of half the panel or more) and slow_gaps (intervals over 50 ms).
Compare the median of each direction's three flicks. first_large_ms and last_large_ms
measure from press to LVGL refresh completion, excluding final DMA and panel scanout.
Uses the local HIL builds for temporary workloads. Leave the everyday Pomodoro checkpoint alone.
"""
from contextlib import ExitStack
import json
import re
import sys
import termios
import time

import serial

from fixtures import BUILD, inventory, settings_position, temporary_app

WORKLOADS = ("timer", "hello", "stopwatch", "chat", "dashboard", "ambient-probe", "ambient-lvgl")
DRAG_MS = 250   # a brisk flick


def main():
    missing = [key for key in (*WORKLOADS, "pomodoro") if not (BUILD / f"{key}.wasm").is_file()]
    if missing:
        sys.exit("Build the missing workloads with xm app before benchmarking: " + ", ".join(missing))
    s = serial.Serial(sys.argv[1], 115200, timeout=0.05)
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
            for direction, start, end in (("up", 400, 100), ("down", 100, 400)):
                report = scene(f"{name} {direction}", f">press=240,{start},240,{end},{DRAG_MS}", settle=3)
                if name == "apps":
                    expect_app("launcher")
                else:
                    expect_page("settings")
                if report["large_frames"] < 2 or report["last_large_ms"] >= 2900:
                    raise RuntimeError(f"{name} {direction}: missing or incomplete scroll")

    def app(line):
        return ask(line, b"app")

    fixtures = ExitStack()
    try:
        ask(">wake", wait=1)
        ask(">app.stop", wait=1)
        ask(">page=face", wait=1)
        scene("idle face", settle=3)
        scene("apps list open", ">press=240,300,240,60,200")
        expect_app("launcher")
        scene("apps list close", ">press=240,120,240,380,250")
        expect_app("idle")
        ask(">app.launcher", wait=1)
        expect_app("launcher")
        count = len(inventory(app))
        for _ in range(max(0, count - 1)):
            ask(f">press=240,400,240,100,{DRAG_MS}", wait=1.5)
        scene("settings open", f">press=240,{settings_position(count)}")
        expect_page("settings")
        expect_app("idle")
        scroll("settings")
        scene("settings back", ">press=60,240,420,240,250")
        expect_page("face")
        scene("quick open", ">press=240,120,240,320,250")
        expect_page("quick")
        scene("quick idle", settle=2)
        scene("quick close", ">press=240,400,240,200,250")
        expect_page("face")
        with temporary_app(app, "bench-focus", "Focus", BUILD / "pomodoro.wasm"):
            ask(">app.run=bench-focus", wait=2)
            expect_app("running", "bench-focus")
            ask(">press=240,282", wait=0.5)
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
        ask(">press=240,268,240,190,300", wait=1)   # a drag on its time picker
        ask(">press=240,374", wait=0.7)             # its start button, as the earlier script did
        scene("timer", settle=2)
    finally:
        with fixtures:
            ask(">app.stop", wait=1)
            ask(">page=face")


if __name__ == "__main__":
    main()
