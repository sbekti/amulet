"""Serve a single immutable firmware snapshot until Ctrl-C."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import sys
import threading
import time

from firmware import ASSET


class FirmwareHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/" + ASSET:
            self.send_error(404)
            return
        image = self.server.image
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(image)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(image)
        except (BrokenPipeError, ConnectionResetError):
            pass  # Update checks close after the first image header.


def address():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        try:
            sock.connect(("192.0.2.1", 80))  # Route lookup only. No packets sent.
            return sock.getsockname()[0]
        except OSError:
            return socket.gethostname()


def install(image, query):
    # Image and first segment headers, then esp_app_desc_t.app_elf_sha256 (see main/ota.c).
    sha = image[176:208].hex()
    current = query(">bench?", "bench")
    if current["trial"]:
        raise RuntimeError("Wait for the running firmware to confirm")
    if current["sha"] == sha:
        return current
    if not current["usb"] and current["battery_pct"] < 30:
        raise RuntimeError("Need a valid battery reading of at least 30%")
    check = query(">update.check", "update")
    deadline = time.monotonic() + 45
    while check["ok"] and check["busy"]:
        if time.monotonic() >= deadline:
            raise TimeoutError("Update check timed out")
        time.sleep(0.5)
        check = query(">update?", "update")
    if not check["ok"] or not check["available"]:
        raise RuntimeError("No bench offer. Check the custom server address and Software Update.")
    # Never repeat the install when a reply is lost. Only a confirmed boot of this ELF counts.
    try:
        if not query(">update.install=" + sha, "update")["ok"]:
            raise RuntimeError("Install refused. Check the offered image and the charm's power.")
    except (ConnectionError, TimeoutError):
        pass
    deadline = time.monotonic() + 180
    while time.monotonic() < deadline:
        time.sleep(1)
        try:
            status = query(">bench?", "bench")
            if status["sha"] == sha:
                if not status["trial"]:
                    return status
            elif status["uptime_us"] < current["uptime_us"] or query(">update?", "update")["failed"]:
                raise RuntimeError("Install failed or rolled back. Inspect Software Update.")
        except (ConnectionError, TimeoutError):
            continue
    raise TimeoutError("Boot unconfirmed. Check wireless status before another update.")


if __name__ == "__main__":
    with ThreadingHTTPServer(("", 8080), FirmwareHandler) as server:
        server.image = Path(sys.argv[1]).read_bytes()
        print(f"Bench firmware on all interfaces. Set Server Address to http://{address()}:8080", flush=True)
        if sys.argv[2:] == ["wifi"]:
            sys.path.insert(0, str(Path(__file__).parent / "bench"))
            from link import wireless_query

            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                status = install(server.image, wireless_query)
                print(f"Confirmed {status['version']} {status['sha']}")
            except (OSError, RuntimeError) as error:
                sys.exit(str(error))
            finally:
                server.shutdown()
                thread.join()
            sys.exit(0)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
