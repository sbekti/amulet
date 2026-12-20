"""Every charm screen, captured for review: a screenshot and the @ui layout (each label's box) of each, scrolled
through, into the output folder's contact sheet. Changes nothing it doesn't put back.
"""
import json

import pytest

from fixtures import CLOSE

PAGES = ("wifi", "bluetooth", "muse", "sound", "display", "battery", "about", "passcode", "datetime")
ROWS = {   # pages reached through a row, from the page named first
    "settings": ("System",),
    "settings/system": ("Software Update", "Reset Options"),
    "settings/wifi": ("Add Network", "Saved Networks"),
    "settings/display": ("Gestures",),
    "settings/datetime": ("Time Zone",),
}


def capture(board, name: str, pages: int = 4):
    """NAME's screenshot and layout, then a third of a screen further down while there's more, up to PAGES views."""
    seen = None
    for i in range(pages):
        items = board.query("")
        texts = [it["text"] for it in items]
        if texts == seen:
            break
        seen = texts
        suffix = f"-{i}" if i else ""
        board.shot(f"{name}{suffix}")
        (board.out / f"{name}{suffix}.json").write_text(json.dumps(items, ensure_ascii=False, indent=1))
        board.scroll("up")


@pytest.fixture
def screens(board):
    board.ask(">wake", "@wake")
    yield board
    board.go("face")


def test_settings_pages(screens):
    board = screens
    board.go("settings")
    capture(board, "settings")
    for page in PAGES:
        board.go(f"settings/{page}")
        capture(board, f"settings-{page}")
    for parent, rows in ROWS.items():
        for row in rows:
            board.go(parent)
            board.ui(text=row).scroll_into_view().tap()
            capture(board, f"{parent.replace('/', '-')}-{row.lower().replace(' ', '-')}")


def test_panels_and_dialogs(screens):
    board = screens
    board.go("face")
    board.swipe("down")
    capture(board, "quick", pages=1)
    board.swipe("up")
    board.swipe("up")
    capture(board, "apps")
    board.swipe("down")
    board.go("settings/system")
    board.ui(text="Reset Options").scroll_into_view().tap()
    board.ui(text="Reset Preferences").tap()
    capture(board, "dialog-reset-preferences", pages=1)
    board.swipe("back")
    board.go("settings/wifi")
    board.tap("set.wifi.add")
    board.ui(text="Other Network").scroll_into_view().tap()
    capture(board, "keyboard", pages=1)
    board.ui(text=CLOSE).tap()
