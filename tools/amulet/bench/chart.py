"""Show a PPK2 owner's live trace in a browser on this computer.

It only reads the file that ppk2_profile.py hold --live writes. It never opens
the PPK2 or talks to its owner, so stopping it can't affect the charm.
"""
import argparse
import html
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

PORT = 4560
CHUNK = 4 * 1024 * 1024
PAGE = Path(__file__).with_name("chart.html")


def read_lines(path, offset):
    """Whole lines from a byte offset. The next offset is this one plus the length returned."""
    with open(path, "rb") as file:
        file.seek(offset)
        data = file.read(CHUNK)
    return data[:data.rfind(b"\n") + 1]


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        # Another site's name can be pointed at 127.0.0.1. Answer only to our own.
        if self.headers.get("Host", "").rpartition(":")[0] not in ("127.0.0.1", "localhost"):
            return self.send_error(403)
        try:
            if url.path == "/":
                live = self.server.live
                page = PAGE.read_text(encoding="utf-8").replace("{{recording}}", html.escape(live.parent.name))
                self.reply("text/html; charset=utf-8", page.encode())
            elif url.path == "/live":
                offset = int(parse_qs(url.query).get("from", ["0"])[0])
                self.reply("application/x-ndjson", read_lines(self.server.live, max(0, offset)))
            else:
                self.send_error(404)
        except ValueError:
            self.send_error(400)
        except OSError as error:
            self.send_error(500, str(error.strerror))

    def reply(self, kind, body):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Security-Policy",
                         "default-src 'none'; connect-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def serve(live, port=PORT):
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    server.live = live
    return server


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("live", type=Path, help="the file given to ppk2_profile.py hold --live")
    args = parser.parse_args()
    if not args.live.is_file():
        parser.error(f"No live trace at {args.live}")
    print(f"http://127.0.0.1:{PORT}", flush=True)
    serve(args.live.resolve()).serve_forever()
