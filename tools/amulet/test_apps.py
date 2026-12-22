import hashlib
import json
import unittest

from apps import MAX_APPS, catalog, entry

MANIFEST = {"api": "1.7", "name": "timer", "title": "Timer", "description": "Count down.", "icon": "timer",
            "color": "red"}


def module(manifest):
    """A WebAssembly module holding only a manifest, in a custom section."""
    name = b"gadget.manifest"
    body = bytes([len(name)]) + name + json.dumps(manifest).encode() + b"\0"
    return b"\0asm\1\0\0\0" + bytes([0, len(body) & 127 | 128, len(body) >> 7]) + body


class AppsTest(unittest.TestCase):
    def test_entry_describes_the_built_module(self):
        wasm = module(MANIFEST)
        self.assertEqual(entry("timer", wasm), {
            "id": "timer", "name": "Timer", "description": "Count down.", "icon": "timer", "color": "red",
            "api": "1.7", "bytes": len(wasm), "sha256": hashlib.sha256(wasm).hexdigest()})

    def test_entry_refuses_what_the_charm_would(self):
        for change in ({"name": "other"}, {"description": None}, {"description": "é" * 48}, {"description": "x" * 61}, {"title": "x" * 48},
                       {"icon": "rocket"}, {"color": "beige"}):
            with self.subTest(change=change), self.assertRaises(SystemExit):
                entry("timer", module(MANIFEST | change))

    def test_catalog_keeps_to_the_charms_limits(self):
        app = entry("timer", module(MANIFEST))
        self.assertEqual(json.loads(catalog([app])), {"version": 1, "apps": [app]})
        for apps in ([], [app] * (MAX_APPS + 1), [app | {"description": "x" * 9000}]):
            with self.assertRaises(SystemExit):
                catalog(apps)


if __name__ == "__main__":
    unittest.main()
