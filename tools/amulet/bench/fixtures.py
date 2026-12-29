"""Apps for tests and benchmarks, installed for as long as they run, and the icon glyphs controls show."""
import base64
import hashlib
from contextlib import contextmanager
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1] / "e2e" / "build"

# The icons that apps' buttons show, and the keyboard's Done key
PLAY, PAUSE, NEXT, VOLUME, FOLDER = "\ue037", "\ue034", "\ue044", "\ue050", "\ue2c7"
CHECK, DELETE, EDIT, FORWARD_10, ADD = "\ue5ca", "\ue872", "\ue3c9", "\ue056", "\ue145"
DONE = "\uf00c"
BLUETOOTH_ON, PERSON = "\ue1a7", "\ue7fd"   # in Quick Settings: the second on Lock in Guest Mode


def inventory(command):
    reply = command(">app.list")
    if not reply.get("ok"):
        raise RuntimeError(reply)
    return {a["id"]: a["sha256"] for a in reply["payload"]["apps"]}


@contextmanager
def temporary_app(command, app_id, name, wasm):
    data = wasm.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    existing = inventory(command).get(app_id)
    if existing:
        if existing != digest:
            raise RuntimeError(f"refusing to replace installed {app_id}")
        yield
        return

    try:
        install(command, app_id, name, data)
        yield
    finally:
        if inventory(command).get(app_id) == digest:
            _ok(command(">app.remove=" + app_id))


def _ok(reply):
    if not reply.get("ok"):
        raise RuntimeError(reply)
    return reply


def install(command, app_id, name, data: bytes):
    """Installs an app over the console: its WebAssembly in 768-character base64 lines (muse_input.c's app+=)."""
    text = base64.b64encode(data).decode()
    _ok(command(">app.begin"))
    for i in range(0, len(text), 768):
        _ok(command(">app+=" + text[i:i + 768]))
    return _ok(command(f">app.install.upload={app_id} {name}"))
