"""Apps for tests and benchmarks, installed for as long as they run, and the icon glyphs controls show."""
import base64
import hashlib
from contextlib import contextmanager
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1] / "hil" / "build"

# Icon buttons, Pomodoro's and the text page's: the text ui(text=...) matches is the Material icon.
PLAY, SKIP, RESET, CHECK, CLOSE = "\ue037", "\ue044", "\uf053", "\ue5ca", "\ue5cd"
DONE, BACKSPACE = "\uf00c", "\uf55a"   # the keyboard's, by the text LVGL knows them by


def inventory(command):
    try:
        reply = command(">app.list")
    except TimeoutError:   # a reply lost among the board's log lines: it changes nothing, so ask again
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
            try:
                _ok(command(">app.remove=" + app_id))
            except TimeoutError:
                # A lost acknowledgement must never trigger a second removal.
                if app_id in inventory(command):
                    raise


def _ok(reply):
    if not reply.get("ok"):
        raise RuntimeError(reply)


def install(command, app_id, name, data: bytes, tries: int = 3):
    """Installs an app over the console: its WebAssembly in 768-character base64 lines (muse_input.c's app+=). The
    console can drop a long line's reply; app.begin starts the upload over."""
    text = base64.b64encode(data).decode()
    for attempt in range(tries):
        try:
            _ok(command(">app.begin"))
            for i in range(0, len(text), 768):
                _ok(command(">app+=" + text[i:i + 768]))
            _ok(command(f">app.install.upload={app_id} {name}"))
            return
        except TimeoutError:
            if attempt == tries - 1:
                raise
