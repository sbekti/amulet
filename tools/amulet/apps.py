"""Build every app in apps/ and the list the charm's App Store reads (docs: tools/amulet/OTA.md).

Run it with a Python that has the SDK's compiler (esp32/components/muse_apps/sdk/zig.txt).
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "esp32/components/muse_apps/sdk"
ICONS = SDK.parent / "muse_apps_icons.c"
CATALOG = "apps.json"
NATIVE = {"doom"}   # built and signed by `amulet NAME` or a firmware release, into their build-charm
PRIVATE = {"bounce"}   # for the owner's charm only: they need files that can't be published
SIGNATURE = 4096    # the end of a native app's file, another one each time it is signed
# What the charm takes: muse_apps_catalog.h and muse_apps_online.h.
MAX_APPS, MAX_CATALOG = 24, 8192
MAX_BYTES = {"id": 31, "name": 47, "description": 95}
# Three lines at most, so an app's main button is on its first screen.
MAX_DESCRIPTION = 60

sys.path.insert(0, str(SDK))
from build import read_module  # noqa: E402


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def names(pattern):
    """The launcher's glyphs or colours: the charm refuses an app with any other."""
    return re.findall(pattern, ICONS.read_text())


def entry(folder, module):
    """An app's line in the list, all of it from the built module."""
    raw = read_module(module)[2].get("gadget.manifest")
    check(raw, f"{folder}: no GADGET_MANIFEST")
    manifest = json.loads(raw.rstrip(b"\0"))
    check(manifest.get("name") == folder, f"{folder}: the manifest's name must be the folder's")
    app = {"id": folder, "name": manifest.get("title"), "description": manifest.get("description"),
           "icon": manifest.get("icon"), "color": manifest.get("color"), "api": manifest.get("api"),
           "bytes": len(module), "sha256": hashlib.sha256(module).hexdigest()}
    for key in ("name", "description", "icon", "color", "api"):
        check(isinstance(app[key], str) and app[key], f"{folder}: the manifest needs its {key}")
    for key, most in MAX_BYTES.items():
        check(len(app[key].encode()) <= most, f"{folder}: {key} is over {most} bytes")
    check(len(app["description"]) <= MAX_DESCRIPTION, f"{folder}: description is over {MAX_DESCRIPTION} characters")
    check(app["icon"] in names(r"GLYPH\((\w+), \""), f"{folder}: no icon {app['icon']}")
    check(app["color"] in names(r'\{"(\w+)", 0x'), f"{folder}: no color {app['color']}")
    return app


def catalog(apps):
    check(0 < len(apps) <= MAX_APPS, f"The App Store holds 1 to {MAX_APPS} apps, not {len(apps)}")
    text = json.dumps({"version": 1, "apps": apps}, ensure_ascii=False, separators=(",", ":")).encode()
    check(len(text) <= MAX_CATALOG, f"{CATALOG} is {len(text)} bytes, over {MAX_CATALOG}")
    return text


def add(name, module, out):
    app = entry(name, module)
    (out / f"{app['sha256']}.wasm").write_bytes(module)
    return app


def native(name, built, published):
    """A signed app and its data. published: the App Store's copy, kept when only the signature is new, so no charm gets an
    update that changes nothing."""
    module = (built / f"{name}.wasm").read_bytes()
    code = read_module(module)[2].get("gadget.native")
    check(code, f"{name}: no signed module")
    data = built / f"{code[32:96].decode()}.data"   # muse_native_header_t names it
    check(data.exists() and hashlib.sha256(data.read_bytes()).hexdigest() == data.stem, f"{name}: no {data.name}")
    if published and module[:-SIGNATURE] == published[:-SIGNATURE]:
        module = published
    return module, data


def build(sources, out, published=None):
    out.mkdir(parents=True, exist_ok=True)
    for old in [*out.glob("*.wasm"), *out.glob("*.data"), out / CATALOG]:
        old.unlink(missing_ok=True)
    apps = []
    for folder in sorted(p for p in sources.iterdir() if p.is_dir() and p.name not in PRIVATE):
        if folder.name in NATIVE:
            built = folder / "build-charm"
            if not (built / f"{folder.name}.wasm").exists():
                print(f"Left out {folder.name}: run `amulet {folder.name}` first")
                continue
            module, data = native(folder.name, built, published and (published / f"{folder.name}.wasm").read_bytes())
            shutil.copy(data, out)
            apps.append(add(folder.name, module, out))
            continue
        with tempfile.TemporaryDirectory() as tmp:
            wasm = Path(tmp) / folder.name / "app.wasm"
            wasm.parent.mkdir()
            subprocess.run([sys.executable, SDK / "build.py", folder, "-o", wasm], check=True)
            module = wasm.read_bytes()
        apps.append(add(folder.name, module, out))
    (out / CATALOG).write_bytes(catalog(apps))
    print(f"{len(apps)} apps in {out}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path, help=f"where {CATALOG} and the apps go")
    parser.add_argument("--published", type=Path, help="a folder with the native apps that the App Store has now")
    args = parser.parse_args()
    build(ROOT / "apps", args.out, args.published)
