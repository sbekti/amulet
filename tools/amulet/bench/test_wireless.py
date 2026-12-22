"""Exercise the real TLS and local socket transports without a charm."""
import asyncio
import base64
import io
import json
import os
from pathlib import Path
import ssl
import tempfile
import unittest
from unittest.mock import patch

import wireless

CLI = Path(__file__).resolve().parents[1] / "amulet"
VENV = Path(".local/share/amulet/venv")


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
        self.path.parent.mkdir(parents=True)
        self.keyfile = self.path.with_name("test.key")
        self.target = self.keyfile.with_suffix(".host")
        self.enterContext(patch.multiple(wireless, KEY=self.keyfile, TARGET=self.target, WIRELESS_SOCKET=self.path))
        self.key = os.urandom(16)
        self.bridge = wireless.Bridge(self.key, True)
        self.server = await asyncio.start_server(self.bridge.charm, "127.0.0.1", 0,
                                                 ssl=wireless.context_for(self.key, server=True))
        self.addCleanup(self.server.close)

    async def connect(self, key):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE  # PSK-only suite
        context.maximum_version = ssl.TLSVersion.TLSv1_2
        context.set_ciphers("PSK-AES128-GCM-SHA256")
        context.set_psk_client_callback(lambda hint: ("amulet", key))
        return await asyncio.open_connection(*self.server.sockets[0].getsockname(), ssl=context)

    async def test_computer_initiates_and_checks_greeting_before_saving(self):
        greetings = iter((b"unknown\n", b"AMULET/1\n"))

        async def charm(reader, writer):
            writer.write(next(greetings))
            await writer.drain()
            writer.close()

        async with await asyncio.start_server(charm, "127.0.0.1", 0,
                                              ssl=wireless.context_for(self.key, server=True)) as server:
            with patch.object(wireless, "PORT", server.sockets[0].getsockname()[1]):
                with self.assertRaises(ConnectionError):
                    await wireless.pair("127.0.0.1", self.key)
                self.assertFalse(self.keyfile.exists())
                await wireless.pair("127.0.0.1", self.key)
                self.assertEqual(self.keyfile.read_bytes(), self.key)

    async def test_host_initiated_console_closes_on_disconnect(self):
        await self.check_console("127.0.0.1")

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
            await self.check_console("tailscale:100.64.0.1")

    async def check_console(self, host):
        async def charm(reader, writer):
            writer.write(b"AMULET/1\n")
            writer.write(await reader.readline())
            await writer.drain()
            writer.close()

        async with asyncio.timeout(5), await asyncio.start_server(
            charm, "127.0.0.1", 0, ssl=wireless.context_for(self.key, server=True)
        ) as server:
            with patch.object(wireless, "PORT", server.sockets[0].getsockname()[1]):
                task = asyncio.create_task(wireless.maintain(host, self.key))
                try:
                    while not self.path.exists():
                        await asyncio.sleep(0)
                    self.assertEqual(self.target.read_text().strip(), host)
                    reader, client = await asyncio.open_unix_connection(self.path)
                    client.write(b">status\n")
                    self.assertEqual(await reader.read(), b">status\n")
                    client.close()
                    await client.wait_closed()
                    self.assertFalse(self.path.exists())
                finally:
                    task.cancel()
                    with self.assertRaises(asyncio.CancelledError):
                        await task

    async def test_wrong_key_never_opens_the_console(self):
        loop = asyncio.get_running_loop()
        loop.set_exception_handler(lambda loop, ctx: None)  # expected failed server handshake
        with self.assertRaises(OSError):
            await self.connect(os.urandom(16))
        self.assertFalse(self.keyfile.exists())
        self.assertFalse(self.path.exists())

    async def test_only_a_matching_arm_delays_reconnect(self):
        async with asyncio.timeout(5):
            reader, board = await self.connect(self.key)
            board.write(b"AMULET/1\n")
            while not self.path.exists():
                await asyncio.sleep(0)
            rx, client = await asyncio.open_unix_connection(self.path)
            command = b">measure=0123456789abcdef,wifi-on,60\n"
            client.write(command)
            self.assertEqual(await reader.readline(), command)
            board.write(b'@armed {"id":"0000000000000000","seconds":60}\n')
            await rx.readline()
            self.assertEqual(self.bridge.reconnect_at, 0)
            board.write(b"@arm")
            self.assertEqual(await rx.readexactly(4), b"@arm")
            start = asyncio.get_running_loop().time()
            board.write(b'ed {"id":"0123456789abcdef","seconds":60}\n')
            await rx.readline()
            self.assertAlmostEqual(self.bridge.reconnect_at - start, 80, delta=1)
            client.close()
            board.close()
            await board.wait_closed()

    async def cli(self, *args):
        return await asyncio.create_subprocess_exec(CLI, "--wifi", *args, stdout=asyncio.subprocess.PIPE,
                                                    stderr=asyncio.subprocess.STDOUT,
                                                    env=dict(os.environ, HOME=str(self.home), PYTHONDONTWRITEBYTECODE="1"))

    async def test_full_size_snapshot_through_cli(self):
        async with asyncio.timeout(10):
            reader, board = await self.connect(self.key)
            board.write(b"AMULET/1\n")
            while not self.path.exists():
                await asyncio.sleep(0)
            path = self.home / "screen.png"
            proc = await self.cli("shot", path)
            self.assertEqual(await reader.readline(), b"p\n")
            row = (base64.b64encode(bytes(144)) + b"\n") * 6 + base64.b64encode(bytes(96)) + b"\n"
            board.write(b"SNAP BEGIN 480 480 144\n" + row * 480 + b"SNAP END\n")
            out, _ = await proc.communicate()
            self.assertEqual(proc.returncode, 0, out)
            self.assertEqual(path.read_bytes()[16:24], (480).to_bytes(4) * 2)
            board.close()
            await board.wait_closed()

    async def test_refusal_fails_the_command_without_replay(self):
        async with asyncio.timeout(5):
            reader, board = await self.connect(self.key)
            board.write(b"AMULET/1\n")
            while not self.path.exists():
                await asyncio.sleep(0)
            proc = await self.cli("console", ">unsupported")
            self.assertEqual(await reader.readline(), b">unsupported\n")
            board.write(b"@error unsupported\n")
            out, _ = await proc.communicate()
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn(b"@error unsupported", out)
            board.close()
            await board.wait_closed()

    @unittest.skipUnless((Path.home() / VENV).is_dir(), "requires amulet setup")
    async def test_sound_journey_over_wireless_cli(self):
        (self.home / VENV).parent.mkdir(parents=True)
        (self.home / VENV).symlink_to(Path.home() / VENV)
        device = dict(volume=50, speaker=True, mic_gain=0, brightness=40, sleep=30)
        async with asyncio.timeout(15):
            reader, board = await self.connect(self.key)
            board.write(b"AMULET/1\n")
            while not self.path.exists():
                await asyncio.sleep(0)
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
            await board.wait_closed()

    async def test_forward_only_complete_lines_and_disconnect_on_link_loss(self):
        async with asyncio.timeout(5):
            for _ in range(2):
                reader, board = await self.connect(self.key)
                board.write(b"AMULET/1\n")
                while not self.path.exists():
                    await asyncio.sleep(0)
                self.assertEqual(self.keyfile.read_bytes(), self.key)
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
                await board.wait_closed()
