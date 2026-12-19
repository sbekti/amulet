#!/usr/bin/env python3
"""Frame rates of the UI's motion, on the bench host (xm fps).
  fps.py PORT
Drives each scene with bench words (press= drags, page=, app.run=) and prints the board's
frame meter (>fps, muse_ui_fps_report) for each, one JSON line per scene.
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

    def send(line, wait=0.0):
        s.write(line.encode() + b"\n")
        end = time.monotonic() + wait
        while time.monotonic() < end:
            s.read(4096)

    def meter():
        s.reset_input_buffer()
        s.write(b">fps\n")
        buf, end = b"", time.monotonic() + 3
        while time.monotonic() < end:
            buf += s.read(4096)
            m = re.search(rb"@fps (\{.*?\})", buf)
            if m:
                return json.loads(m.group(1))
        return None

    def scene(name, setup, motion, settle=1.0):
        for line, wait in setup:
            send(line, wait)
        meter()   # starts over
        for line, wait in motion:
            send(line, wait)
        time.sleep(settle)   # the throw and the snap
        print(json.dumps({"scene": name, **(meter() or {})}), flush=True)

    flick_left = f">press=420,240,60,240,{DRAG_MS}"
    flick_right = f">press=60,240,420,240,{DRAG_MS}"
    flick_up = f">press=240,400,240,80,{DRAG_MS}"
    flick_down = f">press=240,80,240,400,{DRAG_MS}"
    send(">wake", 1)
    send(">app.stop", 1)
    scene("idle face", [(">page=face", 1)], [], settle=3)
    scene("home swipe", [(">page=face", 1)], [(flick_left, 1.2), (flick_right, 1.2)], settle=0)
    scene("apps list open", [(">page=face", 1)], [(">press=240,300,240,60,200", 0)], settle=1.2)
    scene("apps list scroll", [], [(flick_up, 1.2), (flick_down, 1.2)], settle=0)
    scene("settings scroll", [(">app.stop", 1), (">page=settings", 1)], [(flick_up, 1.2), (flick_down, 1.2)],
          settle=0)
    scene("pomodoro", [(">page=face", 1), (">app.run=pomodoro", 2), (">app.event=2,1,1", 0.5)], [], settle=3)
    send(">app.stop", 1)
    send(">page=face")


if __name__ == "__main__":
    main()
