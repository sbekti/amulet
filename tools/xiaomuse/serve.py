"""Serve a single immutable firmware snapshot until Ctrl-C."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import sys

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


if __name__ == "__main__":
    with ThreadingHTTPServer(("", 8080), FirmwareHandler) as server:
        server.image = Path(sys.argv[1]).read_bytes()
        print(f"Bench firmware on all interfaces. Set Server Address to http://{address()}:8080", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
