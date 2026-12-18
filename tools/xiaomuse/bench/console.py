#!/usr/bin/env python3
"""A board's serial console, on the bench host (xm console, log, heap).

  console.py PORT [LINE] [--until REGEX] [--secs N]

Sends LINE, if given, as one console line, then prints what the board logs:
with --until, only the first line matching REGEX (exit 1 if none comes within
--secs); after LINE, until the board has been quiet for a second; otherwise
for --secs. Opening the port doesn't reset the board.
"""
import argparse
import re
import sys
import time

import serial

QUIET_S = 1.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("line", nargs="?")
    ap.add_argument("--until")
    ap.add_argument("--secs", type=float, default=10)
    a = ap.parse_args()
    until = re.compile(a.until) if a.until else None

    s = serial.Serial(a.port, 115200, timeout=0.1)
    try:   # as shot.py: closing drops DTR, and DTR low with RTS high resets the chip
        import termios
        attrs = termios.tcgetattr(s.fd)
        attrs[2] &= ~termios.HUPCL
        termios.tcsetattr(s.fd, termios.TCSANOW, attrs)
    except (ImportError, AttributeError, OSError):
        pass
    if a.line:
        s.reset_input_buffer()
        s.write(a.line.encode() + b"\n")

    start = heard = time.monotonic()
    buf = b""
    while time.monotonic() - start < a.secs:
        chunk = s.read(4096)
        now = time.monotonic()
        if not chunk:
            if a.line and not until and now - heard > QUIET_S:
                break
            continue
        heard = now
        *lines, buf = (buf + chunk).split(b"\n")
        for raw in lines:
            text = raw.decode("utf-8", "replace").rstrip("\r")
            if not until:
                print(text, flush=True)
            elif until.search(text):
                print(text)
                return 0
    if until:
        return 1
    if buf:
        print(buf.decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
