"""Read subscription windows from local CLIs. Serve only normalized readings over TLS."""
import argparse
import hmac
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import logging
import math
import os
from pathlib import Path
import selectors
import ssl
import subprocess
import sys
import tempfile
import time

CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "xiaomuse" / "usage"


def window(minutes, used, reset):
    if (type(minutes) is int and 0 < minutes <= 525600 and type(used) in (int, float)
            and math.isfinite(used) and 0 <= used <= 100 and type(reset) is int and reset > 0):
        return {"minutes": minutes, "used": round(used, 2), "reset": reset}


def claude(data):
    limits = data.get("rate_limits") or {}
    for name, minutes in (("five_hour", 300), ("seven_day", 10080)):
        item = limits.get(name) or {}
        yield window(minutes, item.get("used_percentage"), item.get("resets_at"))


def codex(data):
    limits = (data.get("rateLimitsByLimitId") or {}).get("codex") or data.get("rateLimits") or {}
    for name in ("primary", "secondary"):
        item = limits.get(name) or {}
        yield window(item.get("windowDurationMins"), item.get("usedPercent"), item.get("resetsAt"))


def save(provider, readings):
    windows = [w for w in readings if w]
    if not windows:
        return
    CACHE.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=CACHE, mode="w", delete=False) as f:
        json.dump({"observed": int(time.time()), "windows": windows}, f)
    os.replace(f.name, CACHE / provider)


def poll_codex():
    with subprocess.Popen(["codex", "app-server"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL, bufsize=0) as proc, selectors.DefaultSelector() as ready:
        try:
            ready.register(proc.stdout, selectors.EVENT_READ)
            def send(request):
                proc.stdin.write(json.dumps(request).encode() + b"\n")

            send({"id": 1, "method": "initialize", "params": {
                "clientInfo": {"name": "xiaomuse", "version": "1"}}})
            deadline = time.monotonic() + 12
            while ready.select(max(0, deadline - time.monotonic())):
                line = proc.stdout.readline()
                if not line:
                    break
                reply = json.loads(line)
                if reply.get("id") == 1 and "result" in reply:
                    send({"method": "initialized"})
                    send({"id": 2, "method": "account/rateLimits/read"})
                elif reply.get("id") == 2:
                    if "result" not in reply:
                        raise RuntimeError("Codex limits unavailable")
                    save("codex", codex(reply["result"]))
                    return
            raise TimeoutError("Codex did not respond")
        finally:
            if proc.poll() is None:
                proc.kill()


def snapshot():
    now = int(time.time())
    data = {"version": 1, "now": now, "offset": int(time.localtime().tm_gmtoff)}
    for name in ("claude", "codex"):
        try:
            item = json.loads((CACHE / name).read_text())
            observed = item["observed"]
            windows = [window(w["minutes"], w["used"], w["reset"]) for w in item["windows"][:2]]
            if type(observed) is int and 0 < observed <= now and windows and all(windows):
                data[name] = {"observed": observed, "windows": windows}
        except (OSError, ValueError, KeyError, TypeError):
            continue
    return json.dumps(data, separators=(",", ":")).encode()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        auth = self.headers.get("Authorization", "").encode()
        if not hmac.compare_digest(auth, self.server.auth):
            self.send_error(401)
            return
        if self.path != "/v1/usage":
            self.send_error(404)
            return
        body = snapshot()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class Server(HTTPServer):
    def get_request(self):
        client, address = super().get_request()
        client.settimeout(5)
        return self.context.wrap_socket(client, server_side=True), address


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("claude")
    commands.add_parser("codex")
    serve = commands.add_parser("serve")
    serve.add_argument("--bind", required=True)
    serve.add_argument("--port", type=int, default=8443)
    serve.add_argument("--config", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "claude":
        raw = sys.stdin.buffer.read()
        try:
            save("claude", claude(json.loads(raw)))
        except (ValueError, AttributeError, OSError):
            logging.warning("No Claude usage saved")
        sys.stdout.buffer.write(raw)  # preserve the existing status line's input
    elif args.command == "codex":
        poll_codex()
    else:
        token = (args.config / "token").read_bytes().strip()
        if len(token) < 32:
            parser.error("use a random device token of at least 32 bytes")
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(args.config / "cert.pem", args.config / "key.pem")
        with Server((args.bind, args.port), Handler) as server:
            server.auth = b"Bearer " + token
            server.context = context
            server.serve_forever()


if __name__ == "__main__":
    main()
