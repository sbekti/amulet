"""Serve this computer's Claude and Codex usage limits to the charm's Clawdmeter (README.md)."""
import argparse
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from ipaddress import ip_address
import json
import logging
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
from urllib.error import HTTPError
from urllib.request import urlopen

PORT = 4557
EVERYWHERE, HERE = "0.0.0.0", "127.0.0.1"
SESSION, WEEK = 300, 10080   # the windows' lengths, minutes
OK, SIGNED_OUT, UNREAD = 0, 1, 2
POLL_S = 300
RETRY_MAX_S = 1800
REPLY_S = 30
WORKING_S = 90               # since the last line of a session's log
IDLE_S = 60                  # after a finished turn, before it counts as waiting (as Claude Code's idle_prompt)
SETTLE_S = 5                 # a log's last line can follow the hook
WAITING_MAX_S = 600          # then the session was probably closed
HOOK_MAX_BYTES = 1 << 20

NAME = "amulet-usage"
COPY = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "amulet/usage/usage.py"
UNIT = Path(os.environ.get("XDG_CONFIG_HOME", Path.home() / ".config")) / f"systemd/user/{NAME}.service"


class SignedOut(Exception):
    pass


def claude_reset(line, now):
    """The Unix time in "resets Dec 28, 9:30am (UTC)", or 0 for a window that hasn't started."""
    if "resets" not in line:
        return 0
    found = re.search(r"resets (\w{3} \d+)(?:, (\d{4}))?, (\d+)(?::(\d\d))?([ap]m) \(UTC\)", line)
    if not found:
        raise ValueError("Claude's reset time isn't one this version reads")
    day, year, hour, minute, half = found.groups()
    today = datetime.fromtimestamp(now, timezone.utc)
    for guess in [int(year)] if year else [today.year, today.year + 1]:   # the year shows only when it isn't this one
        reset = datetime.strptime(f"{day} {guess} {hour}:{minute or '00'}{half} +0000", "%b %d %Y %I:%M%p %z")
        if reset > today - timedelta(days=1):
            break
    return int(reset.timestamp())


def claude_windows(text, now):
    """Each window's (percent used, reset) by its length, from the text of Claude Code's /usage."""
    windows = {}
    for minutes, name in ((SESSION, "session"), (WEEK, "week (all models)")):
        found = re.search(rf"^Current {re.escape(name)}: (\d+)(?:\.\d+)?% used(.*)$", text, re.MULTILINE)
        if found:
            windows[minutes] = min(int(found[1]), 100), claude_reset(found[2], now)
    if not windows:
        if re.search(r"/login|^Estimated cost:", text, re.MULTILINE):   # signed out, or paying by API key
            raise SignedOut
        raise ValueError("Claude's /usage shows no limits this version reads")
    windows.setdefault(SESSION, (0, 0))   # /usage leaves out a session that hasn't started
    return windows


def read_claude():
    reply = subprocess.run(["claude", "-p", "/usage", "--output-format", "json", "--no-session-persistence"],
                           env=os.environ | {"TZ": "UTC"}, cwd=Path.home(), stdin=subprocess.DEVNULL,
                           capture_output=True, timeout=REPLY_S)
    return claude_windows(json.loads(reply.stdout)["result"], time.time())


def codex_windows(result, now):
    limits = (result.get("rateLimitsByLimitId") or {}).get("codex") or result["rateLimits"]
    windows = {}
    for item in filter(None, (limits.get("primary"), limits.get("secondary"))):
        minutes, used, reset = item["windowDurationMins"], int(item["usedPercent"]), item["resetsAt"] or 0
        if not used and reset > now + minutes * 60 - 60:
            reset = 0   # Codex gives a window that hasn't started the reset it would have
        if minutes in (SESSION, WEEK):
            windows[minutes] = min(used, 100), reset
    if not windows:
        raise ValueError("Codex shows no limits this version reads")
    return windows


def read_codex():
    with subprocess.Popen(["codex", "app-server"], cwd=Path.home(), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL, text=True) as server:
        deadline = threading.Timer(REPLY_S, server.kill)
        deadline.start()
        try:
            for message in ({"id": 1, "method": "initialize",
                             "params": {"clientInfo": {"name": "amulet", "version": "1"}}},
                            {"method": "initialized"},
                            {"id": 2, "method": "account/rateLimits/read"}):
                print(json.dumps(message), file=server.stdin, flush=True)
            for line in server.stdout:
                reply = json.loads(line)
                if reply.get("id") == 2:
                    break
            else:
                raise TimeoutError("Codex didn't answer")
        finally:
            deadline.cancel()
            server.kill()
    if "error" in reply:
        if "authentication required" in reply["error"]["message"]:
            raise SignedOut
        raise ValueError(reply["error"]["message"])
    return codex_windows(reply["result"], time.time())


def written(log):
    try:
        return log.stat().st_mtime
    except OSError:   # not there, or removed since it was listed
        return 0


class Provider:
    """One account: its last reading, and when to take the next."""

    def __init__(self, name, read, logs):
        self.name, self.read, self.logs = name, read, logs
        self.state, self.observed, self.windows = UNREAD, 0, {}
        self.next, self.failures = 0, 0
        self.waits = {}   # a session's log, and when its hook ran and its waiting starts
        self.lock = threading.Lock()   # of waits: each request has a thread

    def due(self, now):
        reset = any(self.observed < at <= now for _, at in self.windows.values())
        return now >= self.next or reset and not self.failures

    def poll(self):
        try:
            self.windows, self.state = self.read(), OK
        except SignedOut:
            self.windows, self.state = {}, SIGNED_OUT
        except Exception as error:   # whatever a CLI's update changes: the last reading stays, and gets old
            self.failures += 1
            self.next = time.time() + min(30 * 2 ** self.failures, RETRY_MAX_S)
            logging.warning("%s: %s", self.name, error)
            return
        self.observed = int(time.time())
        self.next, self.failures = self.observed + POLL_S, 0

    def hook(self, event, now):
        """A session asks something or has finished its turn. Another account's can share the settings with the hook."""
        log = Path(event.get("transcript_path") or "")
        if log.is_relative_to(self.logs):
            with self.lock:
                self.waits[log] = now, now + (IDLE_S if event.get("hook_event_name") == "Stop" else 0)

    def waiting(self, now):
        """Whether a session waits: until its log goes on, which needs no second hook."""
        with self.lock:
            self.waits = {log: (asked, start) for log, (asked, start) in self.waits.items()
                          if now <= start + WAITING_MAX_S and written(log) <= asked + SETTLE_S}
            return any(start <= now for _, start in self.waits.values())

    def working(self, now):
        return any(now - written(log) < WORKING_S for log in self.logs.rglob("*.jsonl"))

    def line(self, now):
        numbers = [self.state, self.observed, 2 if self.waiting(now) else int(self.working(now))]
        for minutes in (SESSION, WEEK):
            numbers += self.windows.get(minutes, (-1, 0))
        return " ".join(map(str, numbers))


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, address, providers):
        super().__init__(address, Handler)
        self.providers, self.asked = providers, threading.Event()
        self.last = None   # who asked last, and when
        threading.Thread(target=self.poll, daemon=True).start()

    def poll(self):
        """Ask the CLIs only after the charm asks: with Clawdmeter closed, nothing runs."""
        while self.asked.wait():
            self.asked.clear()
            for provider in self.providers:
                if provider.due(time.time()):
                    provider.poll()

    def text(self):
        now = time.time()
        head = f"1 {int(now)} {time.localtime(now).tm_gmtoff}"
        return "\n".join([head, *(provider.line(now) for provider in self.providers), ""])

    def status(self):
        if not self.last:
            return f"Nobody has asked since the service started.\n\n{self.text()}"
        client, when = self.last
        who = "this computer or through Tailscale" if client == HERE else client
        return f"Last asked from {who}, {int(time.time() - when) // 60} min ago.\n\n{self.text()}"


class Handler(BaseHTTPRequestHandler):
    timeout = 10

    def log_message(self, *args):
        pass

    def from_here(self):
        """From this computer: such a connection comes from the address it goes to. Through Tailscale without an
        interface, others' do too."""
        return self.client_address[0] == self.connection.getsockname()[0]

    def do_GET(self):
        client = self.client_address[0]
        if ip_address(client).is_global:   # only home networks, Tailscale and this computer
            self.send_error(403)
            return
        if self.path == "/usage":
            self.server.last = client, time.time()
            body = self.server.text().encode()
        elif self.path == "/status" and self.from_here():
            body = self.server.status().encode()
        else:
            self.send_error(404)
            return
        self.server.asked.set()
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        """A hook of Claude Code or Codex."""
        provider = next((p for p in self.server.providers if self.path == f"/{p.name.lower()}"), None)
        length = int(self.headers.get("Content-Length") or 0)
        if not provider or not self.from_here() or not 0 < length <= HOOK_MAX_BYTES:
            self.send_error(404)
            return
        try:
            provider.hook(json.loads(self.rfile.read(length)), time.time())
        except (ValueError, AttributeError, TypeError):
            self.send_error(400)
            return
        self.send_response(204)
        self.end_headers()


def serve(address):
    claude = Path(os.environ.get("CLAUDE_CONFIG_DIR", Path.home() / ".claude"))
    codex = Path(os.environ.get("CODEX_HOME", Path.home() / ".codex"))
    Server((address, PORT), [Provider("Claude", read_claude, claude / "projects"),
                             Provider("Codex", read_codex, codex / "sessions")]).serve_forever()


def systemctl(*args):
    return subprocess.run(["systemctl", "--user", *args]).returncode


def listening(address):
    """Where to listen to be reached at address."""
    try:
        socket.create_server((address, 0)).close()
        return address
    except OSError:
        # Tailscale's userspace networking has no interface: it hands its connections to loopback.
        if shutil.which("tailscale") and address in subprocess.run(["tailscale", "ip"], capture_output=True,
                                                                   text=True).stdout.split():
            return HERE
    sys.exit(f"{address} isn't an address of this computer.")


def installed_address():
    if not UNIT.exists():
        sys.exit("Not installed.")
    return UNIT.read_text().split(" serve ")[1].split()[0]


def reached_here():
    """The address at which this computer reaches the service."""
    address = installed_address()
    return HERE if address == EVERYWHERE else address


def answer(tries=1):
    address = reached_here()
    for left in reversed(range(tries)):
        try:
            with urlopen(f"http://{address}:{PORT}/status", timeout=5) as reply:
                return reply.read().decode()
        except HTTPError:
            sys.exit("An older version of the service runs. Run `amulet usage install` again, with its address if you gave one.")
        except OSError as error:
            if not left:
                sys.exit(f"The service doesn't answer: {error}. See journalctl --user -u {NAME}.")
            time.sleep(0.5)


def home_address():
    """This computer's address on its network. Connecting a UDP socket sends nothing."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect(("192.0.2.1", 9))
        except OSError:
            sys.exit("Connect this computer to your home network first.")
        return probe.getsockname()[0]


def install(address):
    """Run a copy as a user service, so what this checkout holds next doesn't change it."""
    local, enter = listening(address), address
    if address == EVERYWHERE:
        enter = f"{home_address()}\nor its name, for when that changes: {socket.gethostname().split('.')[0]}.local"
    folders = dict.fromkeys(str(Path(found).parent) for tool in ("claude", "codex") if (found := shutil.which(tool)))
    if not folders:
        sys.exit("Install and sign in to Claude Code or Codex first.")
    if UNIT.exists() and (old := installed_address()) != local:
        print(f"It listened on {old} before.")
    COPY.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(__file__, COPY)
    UNIT.parent.mkdir(parents=True, exist_ok=True)
    UNIT.write_text(f"""[Unit]
Description=Claude and Codex usage limits for the charm
StartLimitIntervalSec=0

[Service]
Environment="PATH={':'.join([*folders, '/usr/local/bin', '/usr/bin', '/bin'])}"
ExecStart=/usr/bin/env python3 "{COPY}" serve {local}
Restart=always
RestartSec=10
NoNewPrivileges=yes

[Install]
WantedBy=default.target
""")
    systemctl("daemon-reload")
    systemctl("enable", "--quiet", NAME)
    systemctl("restart", NAME)
    answer(tries=10)
    print(f"On the charm, enter {enter}")


def hooks():
    """What to add to both tools' settings for the charm to say when a session waits for you."""
    address = reached_here()

    def run(name, matcher=None):
        command = f"curl -s -m 2 --data-binary @- http://{address}:{PORT}/{name} || true"
        return [{**({"matcher": matcher} if matcher else {}), "hooks": [{"type": "command", "command": command}]}]
    claude = {"Notification": run("claude", "permission_prompt|idle_prompt|elicitation_dialog"),
              "PreToolUse": run("claude", "AskUserQuestion")}
    codex = {"PermissionRequest": run("codex"), "PreToolUse": run("codex", "request_user_input"), "Stop": run("codex")}
    for file, found in (("~/.claude/settings.json", claude), ("~/.codex/hooks.json", codex)):
        print(f"{file}:\n{json.dumps({'hooks': found}, indent=2)}\n")
    print("Codex asks you to trust its hooks the next time it starts.")


def status():
    installed_address()
    systemctl("--no-pager", "--lines=5", "status", NAME)
    print(f"\n{answer()}", end="")


def uninstall():
    systemctl("disable", "--now", NAME)
    UNIT.unlink(missing_ok=True)
    COPY.unlink(missing_ok=True)
    systemctl("daemon-reload")


def main():
    logging.basicConfig(format="%(message)s")
    parser = argparse.ArgumentParser(prog="amulet usage", description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for run in (install, status, hooks, uninstall, serve):
        command = commands.add_parser(run.__name__)
        command.set_defaults(run=run)
        if run in (install, serve):
            command.add_argument("address", nargs="?", default=EVERYWHERE,
                                 help="listen only on this one of the computer's addresses")
    args = vars(parser.parse_args())
    args.pop("command")
    args.pop("run")(**args)


if __name__ == "__main__":
    main()
