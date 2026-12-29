#!/usr/bin/env python3
"""The charm's console, through the bridge that shares it (bridge.py): amulet console, log, heap, shot.

  link.py usb|wifi console LINE [--until REGEX] [--secs N]
  link.py usb|wifi log SECS
  link.py usb|wifi shot OUT.png
  link.py usb|wifi ui [STEP WHAT]...
  link.py usb|wifi install APP.wasm [ID NAME]

console sends LINE and prints what the charm logs until it has been quiet for 0.3 s, or with --until only
the first line matching REGEX (exit 1 if none comes within --secs).

ui does its steps one after the other, stops at one that fails, and prints what is on the screen then: tap, hold, scroll,
wait or gone with a TEXT or name=NAME, set TEXT (the text field), key left|middle|right, swipe and go PAGE (charm.py).
"""
import argparse
import json
import re
import socket
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[3] / "esp32/tools/muse"))
from snap import decode_snapshot  # noqa: E402
from charm import Charm  # noqa: E402
from fixtures import install  # noqa: E402

QUIET_S = 0.3
FIRST_S = 2   # for a reply to start
SHOT_TIMEOUT_S = 20   # 480x480 RGB565 as base64 lines: about 3 s over USB Serial/JTAG
CACHE = Path.home() / ".cache/amulet"
CONSOLE = {"usb": CACHE / "usb/console", "wifi": CACHE / "wireless/console"}   # the sockets


def write_png(path: Path, w: int, h: int, rgb565: bytes):
    rows = b"".join(
        b"\0" + bytes(c for v in struct.unpack_from(f"<{w}H", rgb565, y * w * 2)
                      for c in ((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3))
        for y in range(h))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class Link:
    def __init__(self, name: str, log=None):
        """NAME: usb or wifi. LOG: a binary file for everything the charm says."""
        self.wifi = name == "wifi"
        self.log = log
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(5)
        try:
            self.sock.connect(str(CONSOLE[name]))
        except OSError:
            self.sock.close()
            raise ConnectionRefusedError("No charm over " + ("Wi-Fi. Run amulet --wifi doctor." if self.wifi else
                                                             "USB. Run amulet doctor.")) from None
        self.buf = b""
        self.pending = []   # lines received and not yet read: a caller can stop at any line
        self.heard = False

    def close(self):
        self.sock.close()

    def send(self, line: str):
        self.sock.sendall(line.encode() + b"\n")

    def lines(self, secs: float, quiet: float | None = None):
        """The charm's lines for up to SECS, or until it has been quiet for QUIET seconds after it first spoke (or
        for FIRST_S when it doesn't)."""
        while self.pending:
            yield self.pending.pop(0)
        start = time.monotonic()
        end, heard = start + secs, None
        while (now := time.monotonic()) < end:
            if quiet is not None and now - (heard or start) >= (quiet if heard else FIRST_S):
                return
            self.sock.settimeout(min(end - now, quiet or 1))
            try:
                chunk = self.sock.recv(65536)
            except TimeoutError:
                continue
            except ConnectionResetError:
                chunk = b""
            if not chunk:
                raise ConnectionError("The link to the charm closed.")
            if self.log:
                self.log.write(chunk)
            self.heard = True
            heard = time.monotonic()
            *lines, self.buf = (self.buf + chunk).split(b"\n")
            self.pending += [raw.decode("utf-8", "replace").rstrip("\r") for raw in lines]
            while self.pending:
                yield self.pending.pop(0)

    def expect(self, pattern: str, timeout: float) -> re.Match:
        """The first line matching PATTERN (tested with its newline, as a serial stream has it)."""
        for text in self.lines(timeout):
            m = re.search(pattern, text + "\n")
            if m:
                return m
        raise TimeoutError(f"no {pattern!r} within {timeout} s")

    def ask(self, line: str, tag: str, secs: float = 10) -> dict:
        """Sends LINE and returns the JSON of its "@TAG {...}" reply."""
        self.send(line)
        for text in self.lines(secs):
            m = re.search(rf"@{tag} (\{{.*\}})$", text)
            if m:
                return json.loads(m.group(1))
        raise TimeoutError(f"no @{tag} reply to {line[:40]}")

    def shot(self, out: Path):
        self.send("p")
        body, inside = [], False
        for line in self.lines(SHOT_TIMEOUT_S):
            if not inside and "SNAP BEGIN" in line:
                inside, line = True, line[line.index("SNAP BEGIN"):]
            if inside:
                body.append(line)
            if "SNAP END" in line:
                w, h, raw = decode_snapshot("\n".join(body) + "\n")
                write_png(out, w, h, raw)
                return
        raise TimeoutError("no screenshot came")


def wireless_query(line, tag):
    link = Link("wifi")
    try:
        return link.ask(line, tag, secs=4)
    finally:
        link.close()


def drive(charm: Charm, steps: list[str]):
    """Does STEPS, a verb and its target each, and prints the screen. Returns what went wrong, if anything did."""
    def ui(target):
        return charm.ui(name=target[5:]) if target.startswith("name=") else charm.ui(text=target)

    verbs = {"tap": lambda t: ui(t).tap(), "hold": lambda t: ui(t).hold(), "scroll": lambda t: ui(t).scroll_into_view(),
             "wait": lambda t: ui(t).wait(), "gone": lambda t: ui(t).wait_gone(),
             "set": charm.set, "key": charm.key, "swipe": charm.swipe, "go": charm.go}
    if len(steps) % 2 or not verbs.keys() >= set(steps[::2]):
        return f"Each step is one of {', '.join(verbs)}, and its target."
    failed = None
    if steps:
        charm.wake()
    for verb, target in zip(steps[::2], steps[1::2]):
        try:
            verbs[verb](target)
        except (AssertionError, KeyError, TimeoutError) as error:
            failed = f"{verb} {'' if verb == 'set' else target}: {error}"
            break
    for item in reversed(charm.query()):
        print(f"{item['x']:4} {item['y']:4} {item['w']:4} {item['h']:4}  {item['text']!r:32} {item['name']}")
    return failed


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("link", choices=CONSOLE)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("console")
    c.add_argument("line")
    c.add_argument("--until")
    c.add_argument("--secs", type=float, default=10)
    sub.add_parser("log").add_argument("secs", type=float)
    sub.add_parser("shot").add_argument("out", type=Path)
    sub.add_parser("ui").add_argument("steps", nargs="*")
    i = sub.add_parser("install")
    i.add_argument("wasm", type=Path)
    i.add_argument("id", nargs="?", default="-")   # its manifest's
    i.add_argument("name", nargs="?", default="")
    a = ap.parse_args()
    link = Link(a.link)
    if a.cmd == "install":
        done = install(lambda line: link.ask(line, "app"), a.id, a.name, a.wasm.read_bytes())
        print(f"installed {done['payload']['id']}")
    elif a.cmd == "shot":
        link.shot(a.out)
        print(a.out)
    elif a.cmd == "ui":
        return drive(Charm(link.send, link.expect), a.steps)
    elif a.cmd == "log":
        if link.wifi:
            link.send(">log.recent")   # what came before, as logcat shows it
        for line in link.lines(a.secs):
            print(line, flush=True)
    else:
        until = re.compile(a.until) if a.until else None
        link.send(a.line)
        for line in link.lines(a.secs, None if until else QUIET_S):
            if line.startswith("@error "):
                sys.exit(line)
            if not until:
                print(line, flush=True)
            elif until.search(line):
                print(line)
                return 0
        if not link.heard:
            sys.exit("No reply. Check the charm's state before repeating the command.")
        return 1 if until else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ConnectionError, TimeoutError) as error:
        sys.exit(str(error))
