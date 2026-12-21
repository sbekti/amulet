"""Exercise the real TLS and local socket transports without a charm."""
import asyncio
import os
from pathlib import Path
import ssl
import tempfile
import unittest
from unittest.mock import patch

import wireless


@unittest.skipUnless(getattr(ssl, "HAS_PSK", False), "requires Python 3.13+ and OpenSSL PSK")
class WirelessTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "console"
        self.keyfile = self.path.with_name("test.key")
        self.enterContext(patch.multiple(wireless, KEY=self.keyfile, WIRELESS_SOCKET=self.path))
        self.key = os.urandom(16)
        bridge = wireless.Bridge(self.key, True)
        self.server = await asyncio.start_server(bridge.charm, "127.0.0.1", 0,
                                                 ssl=wireless.server_context(self.key))
        self.addCleanup(self.server.close)

    async def connect(self, key):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE  # PSK-only suite
        context.maximum_version = ssl.TLSVersion.TLSv1_2
        context.set_ciphers("PSK-AES128-GCM-SHA256")
        context.set_psk_client_callback(lambda hint: ("amulet", key))
        return await asyncio.open_connection(*self.server.sockets[0].getsockname(), ssl=context)

    async def test_wrong_key_never_opens_the_console(self):
        loop = asyncio.get_running_loop()
        loop.set_exception_handler(lambda loop, ctx: None)  # expected failed server handshake
        with self.assertRaises(OSError):
            await self.connect(os.urandom(16))
        self.assertFalse(self.keyfile.exists())
        self.assertFalse(self.path.exists())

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
