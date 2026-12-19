"""Install bench apps only for the lifetime of a test or benchmark."""
import base64
import hashlib
from contextlib import contextmanager
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1] / "hil" / "build"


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

    def send(line):
        reply = command(line)
        if not reply.get("ok"):
            raise RuntimeError(reply)

    text = base64.b64encode(data).decode()
    send(">app.begin")
    for i in range(0, len(text), 768):
        send(">app+=" + text[i:i + 768])
    try:
        send(f">app.install.upload={app_id} {name}")
        yield
    finally:
        if inventory(command).get(app_id) == digest:
            send(">app.remove=" + app_id)


def settings_position(count):
    """Settings follows the installed apps. At the end of a long list it sits above 120 px of padding."""
    return min(118 + 112 * count, 308)
