#!/usr/bin/env python3
"""Frame rates of the UI's motion, on the bench host (xm fps).
  fps.py PORT
Drives each scene with bench words (press= drags, page=, app.run=) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene. For a swipe, read
large_fps (redraws of half the panel or more) and last_large_ms (press to the last one).
Pomodoro is the installed app: xm app apps/pomodoro/pomodoro.c --install.
"""
import json
import re
import sys
import termios
import time

import serial

DRAG_MS = 250   # a brisk flick


def main():
    s = serial.Serial(sys.argv[1], 115200, timeout=0.05)
    attrs = termios.tcgetattr(s.fd)   # as console.py: closing mustn't reset the chip
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(s.fd, termios.TCSANOW, attrs)

    def ask(line, tag=None, wait=0.0):
        """Sends a bench word; with tag, returns its @tag {...} reply, else reads for wait seconds."""
        s.reset_input_buffer()
        s.write(line.encode() + b"\n")
        buf, end = b"", time.monotonic() + (3 if tag else wait)
        while time.monotonic() < end:
            buf += s.read(4096)
            m = tag and re.search(rb"@" + tag + rb" (\{.*\})\r?\n", buf)
            if m:
                return json.loads(m.group(1))
        if tag:
            raise RuntimeError(f"no @{tag.decode()} reply to {line}")
        return None

    def expect_app(state, app=None):
        st = ask(">app.status", b"app")["payload"]
        if st["state"] != state or (app and st.get("id") != app):
            raise RuntimeError(f"expected {state} {app or ''}, got {st}")

    def scene(name, motion=None, settle=1.2):
        ask(">fps", b"fps")   # starts over
        if motion:
            ask(motion)
        time.sleep(settle)   # the drag, the throw and the snap
        print(json.dumps({"scene": name, **ask(">fps", b"fps")}), flush=True)

    flick_left = f">press=420,240,60,240,{DRAG_MS}"
    flick_right = f">press=60,240,420,240,{DRAG_MS}"
    flick_up = f">press=240,400,240,80,{DRAG_MS}"
    flick_down = f">press=240,100,240,400,{DRAG_MS}"   # below a page title
    try:
        ask(">wake", wait=1)
        ask(">app.stop", wait=1)
        ask(">page=face", wait=1)
        scene("idle face", settle=3)
        scene("home left", flick_left)
        scene("home right", flick_right)
        ask(">page=face", wait=1)
        scene("apps list open", ">press=240,300,240,60,200")
        expect_app("launcher")
        scene("apps list close", ">press=240,120,240,380,250")
        expect_app("idle")
        ask(">app.launcher", wait=1)
        expect_app("launcher")
        scene("apps up", flick_up)
        scene("apps down", flick_down)
        ask(">app.stop", wait=1)
        ask(">page=settings", wait=1)
        scene("settings up", flick_up)
        scene("settings down", flick_down)
        ask(">page=face", wait=1)
        ask(">app.run=pomodoro", wait=2)
        expect_app("running", "pomodoro")
        ask(">app.event=2,1,1", wait=0.5)   # start
        scene("pomodoro", settle=3)
        ask(">app.stop", wait=1)
        ask(">app.run=timer", wait=1)
        expect_app("running", "timer")
        ask(">press=240,268,240,190,300", wait=1)   # a drag on its time picker
        ask(">press=240,374", wait=0.7)             # its start button, as the earlier script did
        scene("timer", settle=2)
    finally:
        ask(">app.stop", wait=1)
        ask(">page=face")


if __name__ == "__main__":
    main()
