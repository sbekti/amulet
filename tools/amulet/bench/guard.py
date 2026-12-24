"""Cuts the PPK2's output when the charm draws too much, or when this can't see what it draws (amulet power start).

  guard.py LIVE CONTROL_DIR

It says "guarding" before there is anything to watch, so that the output is turned on only afterwards. It reads the
trace that ppk2_profile.py hold --live writes, and can only turn the output off.
"""
import json
import signal
import sys
import time
from pathlib import Path

from power.ppk2_control import send_command

PEAK_UA, MEAN_UA = 800e3, 300e3   # one sample, and 0.1 s: waking peaks at 626 mA. The PPK2's own limit is 600 mA for long
BLIND_S = 10
stopped = []   # a flag, as an exception could end cut() too: systemd-inhibit passes a stop on, so it comes twice


def watch(live):
    """Returns why the output must go off, or None once the session ended by itself."""
    seen, rest = time.monotonic(), ""
    while not live.exists():
        if stopped:
            return "the guard was stopped"
        if time.monotonic() - seen > BLIND_S:
            return "no trace"
        time.sleep(0.05)
    with live.open() as trace:
        while not stopped:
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
    return "the guard was stopped"


def cut(control):
    """Turns the output off, and keeps trying: a lost reply is safe to ask again. False: the owner had ended, or not yet
    begun. It listens for as long as the output can be on."""
    for _ in range(60):
        try:
            send_command(control, {"op": "power_off", "confirmed": True})
            return True
        except FileNotFoundError:
            return False
        except (OSError, RuntimeError, ValueError) as error:
            failed = error
            time.sleep(1)
    raise failed


def main(live, control):
    signal.signal(signal.SIGTERM, lambda *_: stopped.append(True))   # its service is stopped: that cuts the power too
    print("guarding", flush=True)
    reason = "the guard failed"
    try:
        reason = watch(live)
    finally:
        if reason and cut(control):   # before any word of it: the disk can be full
            print(f"Power cut: {reason}", file=sys.stderr, flush=True)


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
