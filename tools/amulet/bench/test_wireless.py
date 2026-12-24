"""Exercise the real TLS and local socket transports without a charm."""
import asyncio
import base64
import contextlib
import fcntl
from contextlib import asynccontextmanager
import io
import json
import os
from pathlib import Path
import ssl
import tempfile
import unittest
from unittest.mock import patch

import bridge
from link import CONSOLE
import wireless

CLI = Path(__file__).resolve().parents[1] / "amulet"


class TailnetTest(unittest.TestCase):
    @patch("wireless.subprocess.run")
    def test_only_reports_the_requested_peer(self, run):
        peer = dict(TailscaleIPs=["100.64.0.1"], Online=True, Relay="dfw", HostName="private")
        state = dict(BackendState="Running", Peer={"secret": peer})
        run.return_value.returncode = 0
        run.return_value.stdout = json.dumps(state)
        with patch("sys.stdout", new_callable=io.StringIO) as output:
            wireless.tailnet("100.64.0.1")
        self.assertIn("dfw", output.getvalue())
        self.assertNotIn("private", output.getvalue())
        self.assertNotIn("secret", output.getvalue())
        with self.assertRaisesRegex(SystemExit, "absent"):
            wireless.tailnet("100.64.0.2")


@unittest.skipUnless(getattr(ssl, "HAS_PSK", False), "requires Python 3.13+ and OpenSSL PSK")
class WirelessTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.path = self.home / ".cache/amulet/wireless/console"
        self.keyfile = self.home / "test.key"
        self.target = self.keyfile.with_suffix(".host")
        self.enterContext(patch.multiple(wireless, KEY=self.keyfile, TARGET=self.target))
        self.enterContext(patch.dict(CONSOLE, wifi=self.path))
        self.key = os.urandom(16)

    @asynccontextmanager
    async def listening(self, charm, **tls):
        """A charm on this computer: charm(reader, writer) answers each connection."""
        async with await asyncio.start_server(charm, "127.0.0.1", 0, **tls) as server:
            with patch.object(wireless, "PORT", server.sockets[0].getsockname()[1]):
                yield

    def paired(self, charm):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.maximum_version = ssl.TLSVersion.TLSv1_2
        context.set_ciphers("PSK-AES128-GCM-SHA256")
        context.set_psk_server_callback(lambda identity: self.key if identity == "amulet" else b"")
        return self.listening(charm, ssl=context)

    @asynccontextmanager
    async def connected(self, host="127.0.0.1", key=None):
        """The bridge running, and the charm's end of its connection."""
        ends = asyncio.Queue()

        async def charm(reader, writer):
            writer.write(b"AMULET/1\n")
            await ends.put((reader, writer))

        async with self.paired(charm):
            link = asyncio.create_task(wireless.maintain(host, key or self.key))
            try:
                reader, board = await ends.get()
                while not self.path.exists():
                    await asyncio.sleep(0)
                yield reader, board
                board.close()
            finally:
                link.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await link

    async def pair(self, *charms):
        """Pairs with a charm that answers each connection as the next of charms does."""
        answers = iter(charms)

        async def charm(reader, writer):
            await next(answers)(reader, writer)
            writer.close()

        async with asyncio.timeout(10), self.listening(charm):
            with patch("wireless.asyncio.sleep"):
                await wireless.pair("127.0.0.1", "123456")

    async def refuse(self, reader, writer):
        writer.write(wireless.PAIRING)
        await reader.readexactly(384)
        writer.write(bytes(16) + (2).to_bytes(384))
        await reader.readexactly(64)

    async def test_pairing_needs_a_charm_that_is_pairing_and_the_right_pin(self):
        async def not_pairing(reader, writer):
            await reader.read(1)

        async def impostor(reader, writer):
            await self.refuse(reader, writer)
            writer.write(bytes(64))

        for charms, message in (([lambda r, w: asyncio.sleep(0)], "Tap Wireless Debugging"),
                                ([self.refuse, self.refuse], "Wrong PIN"), ([impostor], "doesn't know the PIN")):
            with self.subTest(message), self.assertRaisesRegex(ConnectionError, message):
                await self.pair(*charms)
            self.assertFalse(self.keyfile.exists())

    async def test_a_wrong_key_never_connects(self):
        loop = asyncio.get_running_loop()
        loop.set_exception_handler(lambda loop, ctx: None)  # expected failed server handshake
        async with asyncio.timeout(5), self.paired(lambda reader, writer: None):
            with self.assertRaises(OSError):
                async with bridge.dial(wireless.transport("127.0.0.1", **wireless.tls_for(os.urandom(16))), 5):
                    self.fail("connected")

    async def test_userspace_tailscale_console(self):
        cli = self.home / "tailscale"
        cli.write_text("""#!/usr/bin/env python3
import select, socket, sys
assert sys.argv[1:3] == ["nc", "100.64.0.1"]
local = socket.socket(fileno=0)
peer = socket.create_connection(("127.0.0.1", int(sys.argv[3])))
while True:
    for src in select.select([local, peer], [], [])[0]:
        data = src.recv(16384)
        if not data:
            sys.exit()
        (peer if src is local else local).sendall(data)
""")
        cli.chmod(0o700)
        with patch.dict(os.environ, PATH=f"{self.home}:{os.environ['PATH']}"):
            async with asyncio.timeout(5), self.connected("tailscale:100.64.0.1") as (reader, _):
                self.assertEqual(self.target.read_text().strip(), "tailscale:100.64.0.1")
                _, client = await asyncio.open_unix_connection(self.path)
                client.write(b">status\n")
                self.assertEqual(await reader.readline(), b">status\n")
                client.close()

    async def test_only_a_matching_arm_delays_reconnect(self):
        shared = bridge.Bridge(self.path)
        with patch.object(wireless, "Bridge", return_value=shared):
            await self.check_arm(shared)

    async def check_arm(self, shared):
        async with asyncio.timeout(5), self.connected() as (reader, board):
            rx, client = await asyncio.open_unix_connection(self.path)
            command = b">measure=0123456789abcdef,wifi-on,60\n"
            client.write(command)
            self.assertEqual(await reader.readline(), command)
            board.write(b'@armed {"id":"0000000000000000","seconds":60}\n')
            await rx.readline()
            self.assertEqual(shared.reconnect_at, 0)
            board.write(b"@arm")
            self.assertEqual(await rx.readexactly(4), b"@arm")
            start = asyncio.get_running_loop().time()
            board.write(b'ed {"id":"0123456789abcdef","seconds":60}\n')
            await rx.readline()
            self.assertAlmostEqual(shared.reconnect_at - start, 80, delta=1)
            client.close()
            board.close()

    async def cli(self, *args):
        return await asyncio.create_subprocess_exec(CLI, "--wifi", *args, stdout=asyncio.subprocess.PIPE,
                                                    stderr=asyncio.subprocess.STDOUT,
                                                    env=dict(os.environ, HOME=str(self.home), PYTHONDONTWRITEBYTECODE="1"))

    async def test_a_second_command_names_the_one_that_drives_the_charm(self):
        (self.home / ".cache/amulet").mkdir(parents=True)
        with open(self.home / ".cache/amulet/charm.lock", "w") as lock:
            lock.write("amulet flash in ~/other, since 09:30\n")
            lock.flush()
            fcntl.flock(lock, fcntl.LOCK_EX)
            proc = await self.cli("fps")
            out, _ = await proc.communicate()
        self.assertEqual(proc.returncode, 1)
        self.assertIn(b"in use by amulet flash in ~/other, since 09:30", out)

    async def test_full_size_snapshot_through_cli(self):
        async with asyncio.timeout(10), self.connected() as (reader, board):
            path = self.home / "screen.png"
            proc = await self.cli("shot", path)
            self.assertEqual(await reader.readline(), b"p\n")
            row = (base64.b64encode(bytes(144)) + b"\n") * 6 + base64.b64encode(bytes(96)) + b"\n"
            board.write(b"SNAP BEGIN 480 480 144\n" + row * 480 + b"SNAP END\n")
            out, _ = await proc.communicate()
            self.assertEqual(proc.returncode, 0, out)
            self.assertEqual(path.read_bytes()[16:24], (480).to_bytes(4) * 2)
            board.close()

    async def test_refusal_fails_the_command_without_replay(self):
        async with asyncio.timeout(5), self.connected() as (reader, board):
            proc = await self.cli("console", ">unsupported")
            self.assertEqual(await reader.readline(), b">unsupported\n")
            board.write(b"@error unsupported\n")
            out, _ = await proc.communicate()
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn(b"@error unsupported", out)
            board.close()

    async def test_sound_journey_over_wireless_cli(self):
        device = dict(volume=50, speaker=True, mic_gain=0, brightness=40, sleep=30)
        async with asyncio.timeout(15), self.connected() as (reader, board):
            proc = await self.cli("hil", "sound")
            done = asyncio.create_task(proc.communicate())
            while not done.done():
                line = asyncio.create_task(reader.readline())
                await asyncio.wait([done, line], return_when=asyncio.FIRST_COMPLETED)
                if done.done():
                    line.cancel()
                    break
                word = line.result().decode().strip()
                if word == ">status":
                    reply = "@status " + json.dumps(dict(device=device))
                elif word == ">wake":
                    reply = "@wake"
                elif word == ">page=face":
                    reply = "mg.bench: page face"
                elif word.startswith(">ui.idle="):
                    reply = '@ui.idle {"ms":1}'
                elif word.startswith(">press="):
                    reply = "mg.bench: press 300 ms: pressed"
                elif word.startswith(">ui?"):
                    icon = "\ue050" if device["speaker"] else "\ue04f"
                    reply = "@ui " + json.dumps(dict(w=480, h=480, items=[dict(text=icon)]))
                elif word == ">ui.tap=name=quick.speaker":
                    device["speaker"] = not device["speaker"]
                    reply = '@ui.tap {"ok":true}'
                else:
                    self.fail(word)
                board.write((reply + "\n").encode())
            self.assertEqual(proc.returncode, 0, done.result()[0].decode())
            self.assertTrue(device["speaker"])
            board.close()

    async def test_forward_only_complete_lines_and_disconnect_on_link_loss(self):
        async with asyncio.timeout(5), self.connected() as (reader, board):
            output, client = await asyncio.open_unix_connection(self.path)
            client.write(b">stat")
            client.write(b"us\n")
            self.assertEqual(await reader.readline(), b">status\n")
            board.write(b"@status {}\n")
            self.assertEqual(await output.readline(), b"@status {}\n")
            client.write(b">unfinished")
            board.close()
            self.assertEqual(await output.read(), b"")
            client.close()
            await client.wait_closed()
