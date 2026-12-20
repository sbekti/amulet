#!/usr/bin/env python3
"""The bench server: the only process that opens the board's port, shared on a local TCP port.

  benchd.py LINK PORT          serve LINK (a /dev/serial/by-id path) on 127.0.0.1:PORT until stopped
  benchd.py --start LINK PORT  the same, detached, unless one already runs
  benchd.py --stop             stop it (before esptool takes the port)

Every client receives every byte the board sends, and any client can write: pyserial's socket://PORT and plain
sockets both work. The port stays open while clients come and go, because closing it drops DTR, which can reset the
chip. A reset re-enumerates USB and closes the port; it is reopened when LINK comes back.
"""
import fcntl
import os
import selectors
import signal
import socket
import subprocess
import sys
import termios
import time
from pathlib import Path

import serial

STATE = Path.home() / ".cache/xiaomuse"
LOCK = STATE / "benchd.lock"
SEND_TIMEOUT_S = 2   # a client that can't take the stream this long is dropped, not waited for


def open_port(link):
    try:
        port = serial.Serial(link, 115200, timeout=0)
    except (OSError, serial.SerialException):
        return None
    attrs = termios.tcgetattr(port.fd)
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(port.fd, termios.TCSANOW, attrs)
    return port


def serve(link, tcp_port):
    sel = selectors.DefaultSelector()
    server = socket.create_server(("127.0.0.1", tcp_port))
    sel.register(server, selectors.EVENT_READ, "accept")
    clients = set()
    port = None

    def drop(client):
        sel.unregister(client)
        clients.discard(client)
        client.close()

    while True:
        if port is None:
            port = open_port(link)
            if port:
                sel.register(port, selectors.EVENT_READ, "board")
        for key, _ in sel.select(timeout=0.2):
            if key.data == "accept":
                client, _ = server.accept()
                client.settimeout(SEND_TIMEOUT_S)
                clients.add(client)
                sel.register(client, selectors.EVENT_READ, "client")
            elif key.data == "board":
                try:
                    data = port.read(65536)
                except (OSError, serial.SerialException):
                    data = None
                if not data:   # readable with nothing to read: the device went away
                    sel.unregister(port)
                    port.close()
                    port = None
                    continue
                for client in list(clients):
                    try:
                        client.sendall(data)
                    except OSError:
                        drop(client)
            else:
                try:
                    data = key.fileobj.recv(4096)
                except OSError:
                    data = b""
                if not data:
                    drop(key.fileobj)
                elif port:
                    try:
                        port.write(data)
                    except (OSError, serial.SerialException):
                        pass   # the read side notices and reopens


def main():
    args = sys.argv[1:]
    STATE.mkdir(parents=True, exist_ok=True)
    lock = open(LOCK, "a+")
    if args == ["--stop"]:
        lock.seek(0)
        pid = lock.read().strip()
        if pid:
            try:
                os.kill(int(pid), signal.SIGTERM)
                while True:
                    os.kill(int(pid), 0)
                    time.sleep(0.05)
            except (ProcessLookupError, ValueError):
                pass
        return 0
    detach = args[:1] == ["--start"]
    if detach:
        args = args[1:]
    if len(args) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        return 0   # already serving
    if detach:
        fcntl.flock(lock, fcntl.LOCK_UN)
        log = open(STATE / "benchd.log", "a")
        subprocess.Popen([sys.executable, __file__, *args], stdin=subprocess.DEVNULL, stdout=log, stderr=log,
                         start_new_session=True)
        for _ in range(50):   # until it holds the lock and listens
            try:
                socket.create_connection(("127.0.0.1", int(args[1])), timeout=0.1).close()
                return 0
            except OSError:
                time.sleep(0.05)
        return 1
    lock.seek(0)
    lock.truncate()
    lock.write(str(os.getpid()))
    lock.flush()
    serve(args[0], int(args[1]))


if __name__ == "__main__":
    sys.exit(main())
