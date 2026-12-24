#!/usr/bin/env python3
"""The bench server: the only process that opens the board's port, shared on a local TCP port.

  benchd.py LINK PORT          serve LINK (a /dev/serial/by-id path) on 127.0.0.1:PORT until stopped
  benchd.py --start LINK PORT  the same, detached, unless this version already runs; another one is replaced
  benchd.py --stop             stop it (before esptool takes the port)

Every client receives every byte the board sends, and any client can write: pyserial's socket://PORT and plain
sockets both work. The port stays open while clients come and go, because closing it drops DTR, which can reset the
chip. A reset re-enumerates USB and closes the port; it is reopened when LINK comes back.
"""
import fcntl
import hashlib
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

STATE = Path.home() / ".cache/amulet"
LOCK = STATE / "benchd.lock"
STUCK_S = 5               # a client that takes nothing for this long is dropped,
MAX_BEHIND = 4 << 20      # and one this many bytes behind
NO_BOARD = b"@error the board isn't on USB\r\n"   # the answer to what can't reach it


def open_port(link):
    try:
        port = serial.Serial(link, 115200, timeout=0)
    except (OSError, serial.SerialException):
        return None
    attrs = termios.tcgetattr(port.fd)
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(port.fd, termios.TCSANOW, attrs)
    return port


class Client:
    """A socket, and what it has yet to take: the board's bytes never wait for anyone."""

    def __init__(self, sock):
        sock.setblocking(False)
        self.sock = sock
        self.out = bytearray()
        self.stuck_since = None   # it has taken nothing since then

    def send(self, now):
        """Hands over what the socket takes now. False: it is gone, or stuck for too long."""
        try:
            taken = self.sock.send(self.out) if self.out else 0
        except BlockingIOError:
            taken = 0
        except OSError:
            return False
        del self.out[:taken]
        if taken or not self.out:
            self.stuck_since = None
        elif self.stuck_since is None:
            self.stuck_since = now
        return len(self.out) <= MAX_BEHIND and (self.stuck_since is None or now - self.stuck_since < STUCK_S)


def serve(link, tcp_port, open_port=open_port):
    sel = selectors.DefaultSelector()
    server = socket.create_server(("127.0.0.1", tcp_port))
    sel.register(server, selectors.EVENT_READ)
    clients = {}   # socket: Client
    port = None

    def drop(sock):
        if clients.pop(sock, None):   # two of this round's events can both find it gone
            sel.unregister(sock)
            sock.close()

    def pump(client):
        if not client.send(time.monotonic()):
            drop(client.sock)
        else:
            sel.modify(client.sock, selectors.EVENT_READ | (selectors.EVENT_WRITE if client.out else 0))

    def to_board(client, data):
        nonlocal port
        try:
            if port:
                port.write(data)
                return
        except (OSError, serial.SerialException):
            pass   # the read side notices and reopens
        client.out += NO_BOARD
        pump(client)

    while True:
        if port is None:
            port = open_port(link)
            if port:
                sel.register(port, selectors.EVENT_READ)
        for key, events in sel.select(timeout=0.2):
            if key.fileobj is server:
                sock, _ = server.accept()
                clients[sock] = Client(sock)
                sel.register(sock, selectors.EVENT_READ)
            elif key.fileobj is port:
                try:
                    data = port.read(65536)
                except (OSError, serial.SerialException):
                    data = None
                if not data:   # readable with nothing to read: the device went away
                    sel.unregister(port)
                    port.close()
                    port = None
                    continue
                for client in list(clients.values()):
                    client.out += data
                    pump(client)
            elif client := clients.get(key.fileobj):
                if events & selectors.EVENT_READ:
                    try:
                        data = client.sock.recv(4096)
                    except BlockingIOError:
                        data = None
                    except OSError:
                        data = b""
                    if data == b"":
                        drop(client.sock)
                        continue
                    if data:
                        to_board(client, data)
                if events & selectors.EVENT_WRITE and client.sock in clients:
                    pump(client)
        for client in list(clients.values()):
            if client.stuck_since:
                pump(client)


def version():
    return hashlib.sha256(Path(__file__).read_bytes()).hexdigest()


def running(lock):
    """The process ID and version of the server that holds the lock, or held it last."""
    lock.seek(0)
    pid, _, code = lock.read().strip().partition(" ")
    return pid, code


def stop(lock):
    pid, _ = running(lock)
    if pid:
        try:
            os.kill(int(pid), signal.SIGTERM)
            while True:
                os.kill(int(pid), 0)
                time.sleep(0.05)
        except (ProcessLookupError, ValueError):
            pass


def main():
    args = sys.argv[1:]
    STATE.mkdir(parents=True, exist_ok=True)
    lock = open(LOCK, "a+")
    if args == ["--stop"]:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)   # none runs: the process ID in it may be anyone's by now
        except BlockingIOError:
            stop(lock)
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
        if not detach or running(lock)[1] == version():
            return 0   # already serving
        stop(lock)
        fcntl.flock(lock, fcntl.LOCK_EX)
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
    lock.write(f"{os.getpid()} {version()}")
    lock.flush()
    serve(args[0], int(args[1]))


if __name__ == "__main__":
    sys.exit(main())
