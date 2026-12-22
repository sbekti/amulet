"""Authenticated Wi-Fi bridge. The local console exists only while the charm is connected."""
import argparse
import asyncio
from contextlib import asynccontextmanager
import fcntl
import getpass
import ipaddress
import json
import os
from pathlib import Path
import re
import shutil
import socket
import ssl
import subprocess
import sys

from link import WIRELESS_SOCKET, wireless_query

KEY = Path.home() / ".config/amulet/wireless.key"
TARGET = KEY.with_suffix(".host")
PORT = 4556
UNIT = "amulet-connect.service"


def context_for(key, *, server):
    if not getattr(ssl, "HAS_PSK", False):
        sys.exit("Wireless debugging needs Python 3.13+ with OpenSSL PSK support.")
    if len(key) != 16:
        raise ValueError("Expected 32 hexadecimal digits from the Developer screen.")
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER if server else ssl.PROTOCOL_TLS_CLIENT)
    context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_2
    context.set_ciphers("PSK-AES128-GCM-SHA256")
    if server:
        context.set_psk_server_callback(lambda identity: key if identity == "amulet" else b"")
    else:
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE  # Only the authenticated PSK suite is enabled.
        context.set_psk_client_callback(lambda hint: ("amulet", key))
    return context


def save_key(key):
    KEY.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with os.fdopen(os.open(KEY, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), "wb") as out:
        out.write(key)


@asynccontextmanager
async def transport(host, context):
    if not host.startswith("tailscale:"):
        yield await asyncio.open_connection(host, PORT, ssl=context, ssl_handshake_timeout=5)
        return

    # Userspace tailscaled has no kernel route. Carry the same PSK session over its byte stream.
    address = host.removeprefix("tailscale:")
    local, remote = socket.socketpair()
    try:
        with remote:
            proc = await asyncio.create_subprocess_exec("tailscale", "nc", address, str(PORT),
                                                        stdin=remote, stdout=remote)
    except BaseException:
        local.close()
        raise
    try:
        yield await asyncio.open_connection(sock=local, ssl=context, server_hostname="",
                                            ssl_handshake_timeout=10)
    finally:
        if proc.returncode is None:
            proc.kill()
        await proc.wait()


@asynccontextmanager
async def dial(host, context):
    timeout = 15 if host.startswith("tailscale:") else 10
    async with asyncio.timeout(timeout) as deadline, transport(host, context) as (reader, writer):
        try:
            if await reader.readline() != b"AMULET/1\n":
                raise ConnectionError("Unexpected bench greeting")
            deadline.reschedule(None)
            yield reader, writer
        finally:
            writer.close()


async def pair(host, key):
    async with dial(host, context_for(key, server=False)):
        save_key(key)


async def maintain(host, key):
    context = context_for(key, server=False)
    bridge = Bridge(key, False)
    remembered = False
    while True:
        try:
            async with dial(host, context) as (reader, board):
                if not remembered:
                    try:
                        TARGET.write_text(host + "\n")
                    except OSError as error:
                        print(f"Could not save wireless address: {error}", file=sys.stderr)
                    remembered = True
                await bridge.charm(reader, board, greeted=True)
        except FileNotFoundError:
            raise
        except ssl.SSLError as error:
            sys.exit(f"Authentication failed: {error}")
        except OSError:
            pass  # Sleeping or between networks. Never replay client commands.
        await asyncio.sleep(max(3, bridge.reconnect_at - asyncio.get_running_loop().time()))


class Bridge:
    def __init__(self, key, pairing):
        self.key = key
        self.pairing = pairing
        self.connected = False
        self.reconnect_at = 0

    async def charm(self, reader, board, greeted=False):
        if self.connected:
            board.close()
            return
        self.connected = True
        clients = set()
        ack = None
        duration = 0
        pending = b""

        async def console(incoming, client):
            nonlocal ack, duration, pending
            clients.add(client)
            try:
                while line := await incoming.readline():
                    if not line.endswith(b"\n") or len(line) > 256:
                        break
                    if arm := re.fullmatch(rb">measure=([0-9a-f]{16}),[a-z-]+,([0-9]{1,4})\n", line):
                        duration = int(arm[2])
                        ack = b"@armed " + json.dumps(dict(id=arm[1].decode(), seconds=duration),
                                                     separators=(",", ":")).encode() + b"\n"
                        pending = b""
                    board.write(line)
                    await board.drain()
            except (OSError, ValueError):
                pass
            finally:
                clients.discard(client)
                client.close()

        try:
            if not greeted and await asyncio.wait_for(reader.readline(), 5) != b"AMULET/1\n":
                return
            # A DHCP change can leave the old session blocking a new connection.
            sock = board.get_extra_info("socket")
            if sock.family != socket.AF_UNIX:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPIDLE, 90)
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL, 10)
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPCNT, 3)
            if self.pairing:
                save_key(self.key)
                self.pairing = False
            print("Connected. Use amulet --wifi in another terminal.", flush=True)
            async with await asyncio.start_unix_server(console, WIRELESS_SOCKET, limit=256) as local:
                try:
                    while data := await reader.read(16384):
                        # An accepted arm closes TLS. Even failed TCP retries wake a sleeping station.
                        if ack:
                            if ack in pending + data:
                                self.reconnect_at = asyncio.get_running_loop().time() + duration + 20
                                ack = None
                            else:
                                pending = (pending + data)[-len(ack):]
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
    context = context_for(key, server=True)
    async with await asyncio.start_server(bridge.charm, "0.0.0.0", PORT, ssl=context,
                                         ssl_handshake_timeout=5, limit=256) as server:
        print(f"Waiting for the charm on TCP {PORT}. Ctrl-C stops the bridge.", flush=True)
        await server.serve_forever()


def tailnet(address):
    try:
        result = subprocess.run(["tailscale", "status", "--json"], capture_output=True, timeout=5)
    except subprocess.TimeoutExpired:
        sys.exit("Tailscale status timed out.")
    if result.returncode:
        sys.exit("Cannot read Tailscale status. Check the local Tailscale service.")
    status = json.loads(result.stdout)
    if status.get("BackendState") != "Running":
        sys.exit("Local Tailscale client is not running.")
    for peer in (status.get("Peer") or {}).values():
        if address not in (peer.get("TailscaleIPs") or []):
            continue
        if not peer.get("Online"):
            sys.exit(f"{address} is offline.")
        print(address, "online")
        if peer.get("CurAddr"):
            print("Direct endpoint available")
        elif peer.get("Relay"):
            print("No direct endpoint. Home relay", peer["Relay"])
        print("Received", peer.get("RxBytes", 0), "B   Sent", peer.get("TxBytes", 0), "B")
        print("Check the authenticated bridge with amulet --wifi doctor.")
        return
    sys.exit(f"{address} is absent from the local peer map. Check sign-in and tailnet policy.")


def doctor():
    if not KEY.is_file():
        sys.exit("No paired computer. Run amulet pair HOST.")
    context_for(KEY.read_bytes(), server=False)
    print("Local pairing and TLS support present.")
    if TARGET.is_file():
        print("Last authenticated target", TARGET.read_text().strip())
    try:
        status = wireless_query(">bench?", "bench")
    except (OSError, ValueError):
        sys.exit(f"No authenticated reply. Check amulet connect, the lock screen and TCP {PORT} access.")
    print("Authenticated", status["version"], status["sha"])
    print("Trial" if status["trial"] else "Confirmed", "on USB" if status["usb"] else "without USB")
    if status.get("slot") and status.get("update_slot"):
        print("Running", status["slot"], "  Next update overwrites", status["update_slot"])
    if status.get("wifi_hold_s"):
        print("Wi-Fi nap deferred for", status["wifi_hold_s"], "s")
    print("Uptime", status["uptime_us"] // 1000000, "s   Dropped messages", status["dropped"])


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("pair", "start", "status", "forget", "connect", "devices",
                                            "disconnect", "maintain", "doctor", "tailnet"))
    parser.add_argument("host", nargs="?")
    args = parser.parse_args()
    if args.command == "tailnet" and args.host:
        args.host = "tailscale:" + args.host
    if args.command in ("connect", "tailnet") and not args.host and TARGET.is_file():
        args.host = TARGET.read_text().strip()
    if args.command in ("connect", "maintain") and not args.host:
        parser.error("No saved target. Run amulet connect HOST.")
    if args.command == "tailnet" and not (args.host or "").startswith("tailscale:"):
        parser.error("Run amulet tailnet with the charm's Tailscale IPv4 address.")
    if args.host and args.command not in ("pair", "connect", "maintain", "tailnet"):
        parser.error("Unexpected HOST")
    if args.host and args.host.startswith("tailscale:"):
        address = ipaddress.IPv4Address(args.host.removeprefix("tailscale:"))
        if address not in ipaddress.ip_network("100.64.0.0/10"):
            parser.error("Expected the charm's Tailscale IPv4 address.")
        if not shutil.which("tailscale"):
            parser.error("Install the Tailscale CLI to use tailscale: addresses.")
        if args.command == "tailnet":
            tailnet(str(address))
            return
    if args.command == "doctor":
        doctor()
        return
    if args.command == "devices":
        try:
            print(json.dumps([wireless_query(">bench?", "bench")]))
        except (OSError, TimeoutError):
            print("[]")
        return
    if args.command == "disconnect":
        subprocess.run(["systemctl", "--user", "stop", UNIT], check=True)
        return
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
        TARGET.unlink(missing_ok=True)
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
    if not args.host:
        asyncio.run(serve(key, pairing))  # Older firmware dials the host.
    elif args.command == "maintain":
        asyncio.run(maintain(args.host, key))
    else:
        if pairing:
            asyncio.run(pair(args.host, key))
        os.close(lock)
        subprocess.run(["systemd-run", "--user", "--collect", "--unit", UNIT, "--",
                        sys.executable, str(Path(__file__).resolve()), "maintain", args.host], check=True)
        print("Connecting. Run amulet devices to check the link.")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
