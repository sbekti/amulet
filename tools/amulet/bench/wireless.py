"""Authenticated Wi-Fi bridge. The local console exists only while the charm is connected."""
import argparse
import asyncio
import fcntl
import getpass
import json
import os
from pathlib import Path
import ssl
import sys

from link import WIRELESS_SOCKET, wireless_query

KEY = Path.home() / ".config/amulet/wireless.key"
PORT = 4556


def server_context(key):
    if not getattr(ssl, "HAS_PSK", False):
        sys.exit("Wireless debugging needs Python 3.13+ with OpenSSL PSK support.")
    if len(key) != 16:
        raise ValueError("Expected 32 hexadecimal digits from the Developer screen.")
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_2
    context.set_ciphers("PSK-AES128-GCM-SHA256")
    context.set_psk_server_callback(lambda identity: key if identity == "amulet" else b"")
    return context


class Bridge:
    def __init__(self, key, pairing):
        self.key = key
        self.pairing = pairing
        self.connected = False

    async def charm(self, reader, board):
        if self.connected:
            board.close()
            return
        self.connected = True
        clients = set()

        async def console(incoming, client):
            clients.add(client)
            try:
                while line := await incoming.readline():
                    if not line.endswith(b"\n") or len(line) > 256:
                        break
                    board.write(line)
                    await board.drain()
            except (OSError, ValueError):
                pass
            finally:
                clients.discard(client)
                client.close()

        try:
            if await asyncio.wait_for(reader.readline(), 5) != b"AMULET/1\n":
                return
            if self.pairing:
                KEY.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
                with KEY.open("xb") as out:
                    out.write(self.key)
                self.pairing = False
            print("Connected. Use amulet --wifi in another terminal.", flush=True)
            async with await asyncio.start_unix_server(console, WIRELESS_SOCKET, limit=256) as local:
                try:
                    while data := await reader.read(16384):
                        for client in clients:
                            if client.transport.get_write_buffer_size() > 1024 * 1024:
                                client.close()
                            else:
                                client.write(data)
                finally:
                    local.close()
                    local.close_clients()
        except (OSError, TimeoutError, ValueError) as error:
            print(f"Wireless link failed: {error}", file=sys.stderr)
        finally:
            board.close()
            self.connected = False
            print("Waiting for the charm.", flush=True)


async def serve(key, pairing):
    bridge = Bridge(key, pairing)
    context = server_context(key)
    async with await asyncio.start_server(bridge.charm, "0.0.0.0", PORT, ssl=context,
                                         ssl_handshake_timeout=5, limit=256) as server:
        print(f"Waiting for the charm on TCP {PORT}. Ctrl-C stops the bridge.", flush=True)
        await server.serve_forever()


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("pair", "start", "status", "forget"))
    args = parser.parse_args()
    if args.command == "status":
        print(json.dumps(wireless_query(">bench?", "bench")))
        return
    WIRELESS_SOCKET.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    lock = os.open(WIRELESS_SOCKET.parent, os.O_DIRECTORY)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        sys.exit("Stop the running wireless bridge first.")
    if args.command == "forget":
        KEY.unlink(missing_ok=True)
        print("Local key removed. Tap Forget Computer on the charm to revoke its key.")
        return
    pairing = args.command == "pair"
    if pairing:
        if KEY.exists():
            sys.exit("Already paired. Use wireless start or forget the old pairing first.")
        if not sys.stdin.isatty():
            sys.exit("Enter the key in a private terminal.")
        key = bytes.fromhex(getpass.getpass("Developer > Wireless Debugging key: "))
    else:
        if not KEY.is_file():
            sys.exit("Run amulet wireless pair first.")
        key = KEY.read_bytes()
    asyncio.run(serve(key, pairing))


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError) as error:
        sys.exit(str(error))
