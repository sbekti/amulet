"""Serves the App Store's files until Ctrl-C, or installs firmware over Wi-Fi: serve.py FOLDER | IMAGE STABLE."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).parent / "bench"))
from charm import Charm  # noqa: E402
from firmware import ASSET  # noqa: E402
from link import Link, wireless_query  # noqa: E402


class FirmwareHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        body = self.server.files.get(self.path)
        if body is None:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass  # Update checks close after the first image header.


def address():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        try:
            sock.connect(("192.0.2.1", 80))  # Route lookup only. No packets sent.
            return sock.getsockname()[0]
        except OSError:
            return socket.gethostname()


def custom_server(on):
    """Turns the charm's Custom Update Server on or off, and says which it was. Its address is the owner's to enter."""
    link = Link("wifi")
    try:
        charm = Charm(link.send, link.expect)
        charm.ask(">wake", "@wake")
        charm.idle()
        charm.go("settings/developer")
        switch = charm.ui(text="Custom Update Server").scroll_into_view()
        was = switch.wait()["checked"]
        if was != on:
            switch.tap()
            assert switch.wait()["checked"] == on, "Custom Update Server didn't switch"
        charm.go("face")
        return was
    finally:
        link.close()


def confirmed(query, done, timeout=180):
    """The charm's state once DONE says that it runs what it should and that version has confirmed itself."""
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        time.sleep(1)
        try:
            status = query(">bench?", "bench")
            if done(status) and not status["trial"]:
                return status
        except (ConnectionError, TimeoutError):
            continue
    raise TimeoutError("Boot unconfirmed. Check amulet --wifi doctor before another update.")


def run_stable(stable, query):
    """The charm can't write the slot it runs from, so an update starts from STABLE."""
    if query(">bench?", "bench")["slot"] == stable:
        return
    link = Link("wifi")
    try:
        charm = Charm(link.send, link.expect)
        charm.ask(">wake", "@wake")
        charm.idle()
        charm.go("settings/system")
        charm.ui(text="Software Update").scroll_into_view().tap()
        try:
            charm.ui(text="Previous Version").scroll_into_view().tap()
        except AssertionError:
            raise RuntimeError("The charm can't go back to stable over Wi-Fi now. Use amulet flash, over USB.") from None
        charm.send(">ui.tap=text=Restart")
    finally:
        link.close()
    confirmed(query, lambda status: status["slot"] == stable)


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

    def done(status):
        if status["sha"] != sha and (status["uptime_us"] < current["uptime_us"] or query(">update?", "update")["failed"]):
            raise RuntimeError("Install failed or rolled back. Inspect Software Update.")
        return status["sha"] == sha

    return confirmed(query, done)


if __name__ == "__main__":
    with ThreadingHTTPServer(("", 8080), FirmwareHandler) as server:
        source = Path(sys.argv[1])
        if source.is_dir():
            server.files = {"/" + f.name: f.read_bytes() for f in source.iterdir()}
        else:
            server.files = {"/" + ASSET: source.read_bytes()}
        print(f"On all interfaces. Set Server Address to http://{address()}:8080", flush=True)
        if not source.is_dir():
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                run_stable(sys.argv[2], wireless_query)
                was = custom_server(True)
                try:
                    status = install(server.files["/" + ASSET], wireless_query)
                    print(f"Confirmed {status['version']} {status['sha']}")
                finally:
                    try:
                        was or custom_server(False)
                    except (AssertionError, OSError) as error:
                        print(f"Turn off Custom Update Server in Settings > Developer: {error}", file=sys.stderr)
            except (AssertionError, OSError, RuntimeError) as error:
                sys.exit(str(error))
            finally:
                server.shutdown()
                thread.join()
            sys.exit(0)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
