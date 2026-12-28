import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from apps import MAX_APPS, SIGNATURE, catalog, entry, native, read_module
from avatar.build import pack

MANIFEST = {"api": "1.7", "name": "timer", "title": "Timer", "description": "Count down.", "icon": "timer",
            "color": "red"}


def section(name, content):
    body = bytes([len(name)]) + name + content
    return bytes([0, len(body) & 127 | 128, len(body) >> 7]) + body


def module(manifest):
    """A WebAssembly module holding only a manifest, in a custom section."""
    return b"\0asm\1\0\0\0" + section(b"gadget.manifest", json.dumps(manifest).encode() + b"\0")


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

    def test_removing_an_avatar_never_erases_a_native_apps_data(self):
        with tempfile.TemporaryDirectory() as out:
            (Path(out) / "beaver.signed").write_bytes(b"signed")
            pack(Path(out))
            sections = read_module((Path(out) / "avatar-beaver.wasm").read_bytes())[2]
        self.assertEqual(json.loads(sections["gadget.manifest"])["type"], "avatar")
        self.assertEqual(sections["gadget.avatar"], b"signed")
        self.assertNotIn("gadget.native", sections)   # the charm erases Doom's data with any app that has one

    def test_catalog_keeps_to_the_charms_limits(self):
        app = entry("timer", module(MANIFEST))
        self.assertEqual(json.loads(catalog([app])), {"version": 1, "apps": [app]})
        for apps in ([], [app] * (MAX_APPS + 1), [app | {"description": "x" * 9000}]):
            with self.assertRaises(SystemExit):
                catalog(apps)

    def test_a_native_app_is_new_only_when_more_than_its_signature_is(self):
        data = b"game data"
        name = hashlib.sha256(data).hexdigest()

        def signed(code, signature):
            header = bytes(32) + name.encode() + bytes(4)
            return module(MANIFEST) + section(b"gadget.native", header + code + signature * SIGNATURE)
        with tempfile.TemporaryDirectory() as folder:
            built = Path(folder)
            published, again, changed = signed(b"1", b"a"), signed(b"1", b"b"), signed(b"2", b"b")
            for new, old, kept in ((again, published, published), (changed, published, changed), (again, None, again)):
                (built / "doom.wasm").write_bytes(new)
                with self.assertRaises(SystemExit):   # its data is missing
                    native("doom", built, old)
                (built / f"{name}.data").write_bytes(b"other data")
                with self.assertRaises(SystemExit):
                    native("doom", built, old)
                (built / f"{name}.data").write_bytes(data)
                self.assertEqual(native("doom", built, old), (kept, built / f"{name}.data"))
                (built / f"{name}.data").unlink()


if __name__ == "__main__":
    unittest.main()
