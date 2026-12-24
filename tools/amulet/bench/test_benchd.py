"""The bench server passes on every byte, whatever its clients do, with a pseudo-terminal for the board."""
import os
import pty
import socket
import subprocess
import tempfile
import threading
import time
import tty
import unittest
from pathlib import Path
from unittest import mock

import benchd


class Port:
    """What serve() uses of a pyserial port, on a pseudo-terminal."""

    def __init__(self, fd):
        self.fd = fd
        self.write = lambda data: os.write(fd, data)
        self.close = lambda: None
        self.fileno = lambda: fd

    def read(self, size):
        return os.read(self.fd, size)


class Server(unittest.TestCase):
    on_usb = True

    def setUp(self):
        self.board, theirs = pty.openpty()
        tty.setraw(self.board)
        tty.setraw(theirs)
        os.set_blocking(theirs, False)
        with socket.create_server(("127.0.0.1", 0)) as free:
            self.port = free.getsockname()[1]
        opened = Port(theirs)
        threading.Thread(target=benchd.serve, args=("board", self.port, lambda link: opened if self.on_usb else None),
                         daemon=True).start()

    def client(self):
        for _ in range(100):
            try:
                sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
                self.addCleanup(sock.close)
                time.sleep(0.05)   # accepted
                return sock
            except ConnectionRefusedError:
                time.sleep(0.02)
        self.fail("no bench server")

    def read(self, sock, size):
        data = b""
        while len(data) < size:
            data += sock.recv(65536)
        return data


class WithBoard(Server):
    def test_a_client_that_stops_reading_delays_and_loses_nothing_for_another(self):
        _, reader = self.client(), self.client()   # the first never reads
        stream = b"".join(b"%07d\n" % i for i in range(250_000))   # 2 MB: more than the stalled one's sockets hold
        slowest = [0.0]

        def board():
            for at in range(0, len(stream), 2048):
                start = time.monotonic()
                os.write(self.board, stream[at:at + 2048])
                slowest[0] = max(slowest[0], time.monotonic() - start)

        writer = threading.Thread(target=board)
        writer.start()
        self.assertEqual(self.read(reader, len(stream)), stream)
        writer.join()
        self.assertLess(slowest[0], 0.05)   # the board drops what waits longer

    def test_clients_that_go_away_as_the_board_speaks(self):
        reader = self.client()
        expected = b""
        for i in range(60):
            gone = self.client()
            gone.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\1\0\0\0\0\0\0\0")   # a reset, not a goodbye
            os.write(self.board, b"%02d\n" % i)
            gone.close()
            os.write(self.board, b"--\n")
            expected += b"%02d\n--\n" % i
        self.assertEqual(self.read(reader, len(expected)), expected)

    def test_what_clients_say_reaches_the_board(self):
        one, two = self.client(), self.client()
        one.sendall(b">page?\n")
        self.assertEqual(os.read(self.board, 100), b">page?\n")
        two.sendall(b">wake\n")
        self.assertEqual(os.read(self.board, 100), b">wake\n")


class NoBoard(Server):
    on_usb = False

    def test_a_command_with_no_board_says_so(self):
        client = self.client()
        client.sendall(b">wake\n")
        self.assertEqual(client.recv(100), benchd.NO_BOARD)


class Stop(unittest.TestCase):
    def test_a_process_id_left_by_an_earlier_server_is_not_signaled(self):
        with tempfile.TemporaryDirectory() as tmp, subprocess.Popen(["sleep", "60"]) as other:
            lock = Path(tmp) / "benchd.lock"
            lock.write_text(f"{other.pid} 0")
            with mock.patch.multiple(benchd, STATE=Path(tmp), LOCK=lock), mock.patch("sys.argv", ["benchd.py", "--stop"]), \
                    mock.patch.object(benchd.os, "kill", side_effect=ProcessLookupError) as kill:
                self.assertEqual(benchd.main(), 0)
            kill.assert_not_called()
            other.terminate()


if __name__ == "__main__":
    unittest.main()
