"""Install bench apps only for the lifetime of a test or benchmark."""
import base64
import hashlib
from contextlib import contextmanager
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1] / "hil" / "build"

# Strokes on the 480 x 480 screen, (x1, y1, x2, y2), named for the gesture: tests and benchmarks use these and find=,
# never a layout's coordinates.
SWIPE_UP = (240, 360, 240, 120)      # the face: the apps list; a list: scroll on; Quick Settings: close
SWIPE_DOWN = (240, 120, 240, 360)    # the face: Quick Settings; the apps list at its top: close
PICKER_UP = (240, 260, 240, 150)      # a picker's middle column: on by an option
SWIPE_RIGHT = (30, 160, 400, 160)    # back, from the left edge
EDGE_UP = (240, 470, 240, 300)       # up from the bottom edge: home
CENTRE = (240, 240)                  # a tap on a full-screen target

# Icon buttons, Pomodoro's and the text page's: the text find= matches is the Material icon.
PLAY, PAUSE, SKIP, RESET, CHECK, CLOSE = "\ue037", "\ue034", "\ue044", "\uf053", "\ue5ca", "\ue5cd"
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
            _ok(command(">app.remove=" + app_id))


def _ok(reply):
    if not reply.get("ok"):
        raise RuntimeError(reply)


def install(command, app_id, name, data: bytes):
    """Installs an app over the console: its WebAssembly in 768-character base64 lines (muse_input.c's app+=)."""
    text = base64.b64encode(data).decode()
    _ok(command(">app.begin"))
    for i in range(0, len(text), 768):
        _ok(command(">app+=" + text[i:i + 768]))
    _ok(command(f">app.install.upload={app_id} {name}"))


def find(command, text):
    """The centre of the row or button showing TEXT (find= in muse_input.c), or None when it isn't on the screen.
    command sends a console line and returns its @find reply as JSON."""
    at = command(f">find={text}")
    return (at["x"], at["y"]) if at else None


def scroll_to(find_text, drag, text, tries=8):
    """Calls drag (one swipe up the list) until find_text(TEXT) finds it on the screen; returns its centre."""
    for _ in range(tries):
        at = find_text(text)
        if at:
            return at
        drag()
    raise AssertionError(f"{text!r} never came on the screen")
