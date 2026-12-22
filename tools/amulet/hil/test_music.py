import pytest

from charm import until
from fixtures import FOLDER, NEXT, PAUSE, PLAY, VOLUME


def rows(board):
    """The list's folders and songs in view, top first. A folder's icon is beside its name."""
    items = sorted((i for i in board.query() if i["role"] == "button" and i["text"]), key=lambda i: i["y"])
    icons = [i["y"] + i["h"] // 2 for i in items if i["text"] == FOLDER]
    names = [i for i in items if len(i["text"]) > 1]
    is_folder = [any(abs(i["y"] + i["h"] // 2 - y) < 24 for y in icons) for i in names]
    return ([i["text"] for i, f in zip(names, is_folder) if f], [i["text"] for i, f in zip(names, is_folder) if not f])


def go_home(board):
    board.swipe("home")   # >page? says face under an app too
    until(lambda: board.reply(">app.status", "app", read=True)["payload"]["state"] == "idle", 3, "the app closing")


def test_music_goes_on_at_home(board):
    """Needs Music installed, and a card with songs longer than a few seconds."""
    board.swipe("up")
    board.ui(text="Music").scroll_into_view().tap()
    board.ui(text="Reading your card...").wait_gone()
    if board.ui(text="Try Again").exists():
        board.swipe("back")
        board.swipe("back")
        pytest.skip("no card with songs")
    if board.ui(text=NEXT).exists():   # the last song's player
        board.ask(">key=aux", "key aux pressed")   # a swipe could start on the seek bar
        board.idle()
    for _ in range(4):   # down each list, then into its last folder, until there are songs
        seen = None
        while not rows(board)[1] and rows(board) != seen:
            seen = rows(board)
            board.swipe("nudge")
        folders, songs = rows(board)
        if songs or not folders:
            break
        board.ui(text=folders[-1]).tap()
        until(lambda: rows(board) != (folders, songs), 5, "the folder")
    board.ui(text=songs[0]).scroll_into_view().tap()
    board.ui(text=NEXT).wait()
    if board.ui(text=PLAY).exists():   # that last song
        board.ui(text=PLAY).tap()
    board.ui(text=PAUSE).wait()
    board.ui(text=VOLUME).tap()
    board.ui(name="home.volume").wait()
    board.ui(name="home.volume").wait_gone()   # by itself
    go_home(board)
    board.ui(name="home.music").tap()   # still playing
    board.ui(text=PAUSE).tap()
    board.ui(text=PLAY).wait()
    go_home(board)
    board.ui(name="home.music").wait_gone()
