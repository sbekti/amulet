"""Cuts the PPK2's output when the charm draws too much, or when this can't see what it draws (amulet power start).

  guard.py LIVE CONTROL_DIR

It says "guarding" before there is anything to watch, so that the output is turned on only afterwards. It reads the
trace that ppk2_profile.py hold --live writes, and can only turn the output off.
"""
import json
import sys
import time
from pathlib import Path

from power.ppk2_control import send_command

PEAK_UA, MEAN_UA = 800e3, 300e3   # one sample, and 0.1 s: waking peaks at 626 mA. The PPK2's own limit is 600 mA for long
BLIND_S = 10


def watch(live):
    """Returns why the output must go off, or None once the session ended by itself."""
    seen, rest = time.monotonic(), ""
    while not live.exists():
        if time.monotonic() - seen > BLIND_S:
            return "no trace"
        time.sleep(0.05)
    with live.open() as trace:
        while True:
            *lines, rest = (rest + trace.read()).split("\n")
            for entry in map(json.loads, lines):
                if entry.get("event") == "finish":
                    return None
                if "mean" in entry:
                    seen = time.monotonic()
                    if entry["max"] >= PEAK_UA or entry["mean"] >= MEAN_UA:
                        return f"too much current: {entry}"
            if time.monotonic() - seen > BLIND_S:
                return f"nothing measured for {BLIND_S} s"
            time.sleep(0.05)


def main(live, control):
    print("guarding", flush=True)
    reason = "the guard failed"
    try:
        reason = watch(live)
    finally:
        if reason:
            print(f"Power cut: {reason}", file=sys.stderr, flush=True)
            send_command(control, {"op": "power_off", "confirmed": True})


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
