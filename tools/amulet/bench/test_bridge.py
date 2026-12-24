"""The USB link: bench/pipe.py on a pseudo-terminal in place of the board, shared by bench/bridge.py."""
import asyncio
import errno
import fcntl
import os
import pty
import shutil
import subprocess
import sys
import tempfile
import termios
import tty
import unittest
from contextlib import asynccontextmanager, contextmanager
from pathlib import Path
from unittest.mock import patch

import bridge
import pipe

ON_SYSTEMD = shutil.which("systemd-run") and not subprocess.run(
    ["systemctl", "--user", "show-environment"], capture_output=True).returncode


class Link(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.port = self.home / "port"
        self.console = self.home / "usb/console"
        self.board = None
        self.addCleanup(self.unplug)

    def plug_in(self):
        self.board, theirs = pty.openpty()
        tty.setraw(theirs)
        self.port.symlink_to(os.ttyname(theirs))
        self.theirs = theirs   # held open until the pipe has it: a terminal nobody holds reads as gone

    def unplug(self):
        if self.board is not None:
            os.close(self.theirs)
            os.close(self.board)
            self.port.unlink()
            self.board = None

    def transport(self):
        return bridge.through(sys.executable, str(bridge.PIPE), str(self.port))

    @asynccontextmanager
    async def shared(self):
        """The bridge running, and a function that connects a program to it."""
        async def run():
            async with bridge.dial(self.transport(), 5) as (reader, board):
                await bridge.Bridge(self.console).share(reader, board)

        async def connect():
            streams = await asyncio.open_unix_connection(self.console, limit=1 << 23)
            self.addCleanup(streams[1].close)
            await asyncio.sleep(0.05)   # accepted
            return streams

        link = asyncio.create_task(run())
        try:
            async with asyncio.timeout(20):
                while not self.console.exists():
                    self.assertFalse(link.done(), "the bridge ended")
                    await asyncio.sleep(0.01)
                yield connect
        finally:
            link.cancel()
            await asyncio.gather(link, return_exceptions=True)

    async def heard(self, size=100):
        """What the board gets from its console."""
        return await asyncio.to_thread(os.read, self.board, size)

    async def say(self, data):
        while data:
            data = data[await asyncio.to_thread(os.write, self.board, data[:2048]):]


class WithBoard(Link):
    async def asyncSetUp(self):
        await super().asyncSetUp()
        self.plug_in()

    async def test_every_program_hears_the_board_and_reaches_it(self):
        async with self.shared() as connect:
            (one, to_one), (two, to_two) = await connect(), await connect()
            to_one.write(b">pa")
            to_two.write(b">wake\n")
            self.assertEqual(await self.heard(), b">wake\n")
            to_one.write(b"ge?\n")
            self.assertEqual(await self.heard(), b">page?\n")
            await self.say(b"@page face\r\n")
            for program in (one, two):
                self.assertEqual(await program.readline(), b"@page face\r\n")

    async def test_a_program_that_stops_reading_delays_and_loses_nothing_for_another(self):
        async with self.shared() as connect:
            await connect()   # never reads
            reader, _ = await connect()
            stream = b"".join(b"%07d\n" % i for i in range(1_000_000))   # 8 MB: more than it is allowed to be behind
            speaking = asyncio.create_task(self.say(stream))
            self.assertEqual(await reader.readexactly(len(stream)), stream)
            await speaking

    async def test_programs_that_go_away_as_the_board_speaks(self):
        async with self.shared() as connect:
            reader, _ = await connect()
            for i in range(60):
                _, gone = await connect()
                await self.say(b"%02d\n" % i)
                gone.transport.abort()
                await self.say(b"--\n")
                self.assertEqual(await reader.readexactly(6), b"%02d\n--\n" % i)

    async def test_a_reset_that_takes_the_board_off_usb_keeps_programs_connected(self):
        async with self.shared() as connect:
            reader, writer = await connect()
            self.unplug()
            await asyncio.sleep(0.3)
            writer.write(b">wake\n")
            self.assertEqual(await reader.readexactly(len(pipe.NO_BOARD)), pipe.NO_BOARD)
            self.plug_in()
            await asyncio.sleep(0.5)
            await self.say(b"rst:0x15\r\n")
            self.assertEqual(await reader.readline(), b"rst:0x15\r\n")

    async def test_nothing_else_opens_the_port_meanwhile(self):
        async with self.shared():
            await asyncio.sleep(0.3)
            with self.assertRaises(OSError) as busy:
                open(self.port, "rb", buffering=0)
            self.assertEqual(busy.exception.errno, errno.EBUSY)

    @contextmanager
    def bench_host(self):
        """bridge.usb() on this computer: an ssh that runs the command as sshd does, and units of its own."""
        ssh = self.home / "ssh"
        ssh.write_text('#!/bin/sh\nfor command; do :; done\nexec sh -c "$command"\n')
        ssh.chmod(0o700)
        script = self.home / "pipe.py"
        script.write_text(bridge.PIPE.read_text().replace(pipe.BOARD, str(self.port)))
        units = dict(UNIT=f"amulet-test-pipe-{os.getpid()}", FLASH_UNIT=f"amulet-test-flash-{os.getpid()}")
        with (patch.multiple(bridge, PIPE=script, **units), patch.object(self, "transport", lambda: bridge.usb("bench")),
              patch.dict(os.environ, PATH=f"{self.home}:{os.environ['PATH']}")):
            try:
                yield
            finally:
                subprocess.run(["systemctl", "--user", "stop", *units.values()], capture_output=True)

    @unittest.skipUnless(ON_SYSTEMD, "needs a systemd user session")
    async def test_a_new_link_replaces_one_that_was_left_behind(self):
        with self.bench_host():
            old = await asyncio.create_subprocess_exec(   # its input never ends, as when a connection dies without a word
                "systemd-run", "--user", "--quiet", "--collect", "--pipe", "--wait", f"--unit={bridge.UNIT}",
                "/usr/bin/python3", str(bridge.PIPE), stdin=subprocess.PIPE, stdout=subprocess.PIPE)
            self.assertEqual(await old.stdout.readline(), bridge.GREETING)
            async with self.shared() as connect:
                fcntl.ioctl(self.theirs, termios.TIOCNXCL)   # as a real port's last close does. This test still holds it
                await asyncio.sleep(0.5)   # the next try
                _, writer = await connect()
                writer.write(b">wake\n")
                self.assertEqual(await self.heard(), b">wake\n")
            old.stdin.close()
            await old.wait()

    @unittest.skipUnless(ON_SYSTEMD, "needs a systemd user session")
    async def test_a_link_never_takes_the_board_from_a_flash(self):
        with self.bench_host():
            subprocess.run(["systemd-run", "--user", "--quiet", "--collect", f"--unit={bridge.FLASH_UNIT}", "sleep", "60"], check=True)
            with self.assertRaisesRegex(ConnectionError, "greeting"):
                async with bridge.dial(self.transport(), 5):
                    self.fail("connected")
            subprocess.run(["systemctl", "--user", "is-active", "--quiet", bridge.FLASH_UNIT], check=True)


class NoBoard(Link):
    async def test_a_command_with_no_board_says_so(self):
        async with self.shared() as connect:
            reader, writer = await connect()
            writer.write(b">wake\n")
            self.assertEqual(await reader.readexactly(len(pipe.NO_BOARD)), pipe.NO_BOARD)

    async def test_a_link_that_never_greets_is_an_error(self):
        with self.assertRaisesRegex(ConnectionError, "greeting"):
            async with bridge.dial(bridge.through("true"), 5):
                self.fail("connected")

    def test_two_boards_are_never_guessed_between(self):
        for name in "ab":
            (self.home / name).touch()
        with self.assertRaisesRegex(OSError, "2 ESP32-S3 boards"):
            pipe.find_board(str(self.home / "[ab]"))


if __name__ == "__main__":
    unittest.main()
