"""The chart's server on a temporary file. No PPK2."""
from http.client import HTTPConnection
from pathlib import Path
import tempfile
import threading
import unittest

import chart


class ChartTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.live = Path(directory.name) / "live.jsonl"
        self.live.write_bytes(b'{"t":1}\n{"t":2}\n{"t":')
        self.server = chart.serve(self.live, 0)
        self.addCleanup(self.server.server_close)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.shutdown)

    def get(self, path, host="127.0.0.1:4560"):
        connection = HTTPConnection(*self.server.server_address)
        connection.request("GET", path, headers={"Host": host})
        response = connection.getresponse()
        body = response.read()
        connection.close()
        return response.status, body

    def test_sends_only_whole_new_lines(self):
        status, first = self.get("/live?from=0")
        self.assertEqual((status, first), (200, b'{"t":1}\n{"t":2}\n'))
        self.assertEqual(self.get(f"/live?from={len(first)}"), (200, b""))
        with self.live.open("ab") as file:
            file.write(b"3}\n")
        self.assertEqual(self.get(f"/live?from={len(first)}"), (200, b'{"t":3}\n'))

    def test_page_and_refusals(self):
        status, page = self.get("/")
        self.assertEqual(status, 200)
        self.assertNotIn(b"{{recording}}", page)
        self.assertEqual(self.get("/live?from=x")[0], 400)
        self.assertEqual(self.get("/../chart.py")[0], 404)
        self.assertEqual(self.get("/live", host="attacker.example:4560")[0], 403)


if __name__ == "__main__":
    unittest.main()
