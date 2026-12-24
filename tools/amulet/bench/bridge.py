"""Shares the charm's console between programs: each connects to a Unix socket and gets every byte the charm sends.

  bridge.py HOST   share the board on HOST's USB, until the link ends

wireless.py shares the paired charm the same way. Both run as systemd user services, amulet-usb and amulet-connect.
"""
import asyncio
from contextlib import asynccontextmanager
import json
import os
from pathlib import Path
import re
import shlex
import socket
import sys

from link import CONSOLE

GREETING = b"AMULET/1\n"
LINE = 1024   # session() in esp32/main/charm_wireless.c
MAX_BEHIND = 4 << 20   # a client this many bytes behind is dropped: the charm never waits for one
PIPE = Path(__file__).with_name("pipe.py")
UNIT, FLASH_UNIT = "amulet-pipe", "amulet-flash"   # on the bench host. on_board in amulet runs the second


@asynccontextmanager
async def through(*command, **tls):
    """The input and output of a command, as a connection."""
    local, remote = socket.socketpair()
    try:
        with remote:
            proc = await asyncio.create_subprocess_exec(*command, stdin=remote, stdout=remote)
    except BaseException:
        local.close()
        raise
    try:
        yield await asyncio.open_connection(sock=local, **tls)
    finally:
        if proc.returncode is None:
            proc.kill()
        await proc.wait()


@asynccontextmanager
async def dial(transport, timeout):
    """A connection to the charm, once it has greeted."""
    async with asyncio.timeout(timeout) as deadline, transport as (reader, writer):
        try:
            if await reader.readline() != GREETING:
                raise ConnectionError("Unexpected bench greeting")
            deadline.reschedule(None)
            yield reader, writer
        finally:
            writer.close()


def usb(host):
    """The board on HOST's USB, unless a flash or backup has it. The last pipe can outlive a lost connection, so it is
    stopped first. A computer that stops answering ends the connection after 15 s."""
    pipe = ["systemd-run", "--user", "--quiet", "--collect", "--wait", "--pipe", "--expand-environment=no",
            f"--unit={UNIT}", "--description=The charm's USB link", "/usr/bin/python3", "-c", PIPE.read_text()]
    return through("ssh", "-o", "BatchMode=yes", "-o", "ControlPath=none", "-o", "ConnectTimeout=10",
                   "-o", "ServerAliveInterval=5", host,
                   f"systemctl --user is-active --quiet {FLASH_UNIT} && exit 1; "
                   f"systemctl --user stop {UNIT} 2> /dev/null; exec {shlex.join(pipe)}")


def ready():
    """Tells systemd that commands can connect (sd_notify), if it started this."""
    if address := os.environ.get("NOTIFY_SOCKET"):
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
            notify.sendto(b"READY=1", "\0" + address[1:] if address[0] == "@" else address)


class Bridge:
    def __init__(self, path):
        self.path = path
        self.reconnect_at = 0

    async def share(self, reader, board):
        """Every client gets what READER says, and BOARD gets their whole lines, until the link ends."""
        clients = set()
        ack = None
        duration = 0
        pending = b""

        async def console(incoming, client):
            nonlocal ack, duration, pending
            clients.add(client)
            try:
                while line := await incoming.readline():
                    if not line.endswith(b"\n") or len(line) > LINE:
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
            self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            async with await asyncio.start_unix_server(console, self.path, limit=LINE) as local:
                print("Connected.", flush=True)
                ready()
                try:
                    while data := await reader.read(65536):
                        # An accepted arm closes TLS. Even failed TCP retries wake a sleeping station.
                        if ack:
                            if ack in pending + data:
                                self.reconnect_at = asyncio.get_running_loop().time() + duration + 20
                                ack = None
                            else:
                                pending = (pending + data)[-len(ack):]
                        for client in clients:
                            if client.transport.get_write_buffer_size() > MAX_BEHIND:
                                client.transport.abort()
                            else:
                                client.write(data)
                finally:
                    local.close()
                    local.close_clients()
        except (OSError, TimeoutError, ValueError) as error:
            print(f"The link failed: {error}", file=sys.stderr)
        finally:
            board.close()
            print("Waiting for the charm.", flush=True)


async def share_usb(host):
    async with dial(usb(host), 15) as (reader, board):
        await Bridge(CONSOLE["usb"]).share(reader, board)


if __name__ == "__main__":
    os.umask(0o077)
    try:
        asyncio.run(share_usb(sys.argv[1]))
    except OSError as error:   # TimeoutError too
        sys.exit(f"No USB link to {sys.argv[1]}: {error or 'no answer'}")
