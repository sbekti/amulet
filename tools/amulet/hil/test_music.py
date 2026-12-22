import pytest

from charm import until
from fixtures import PAUSE, PLAY, VOLUME


def test_music_goes_on_at_home(board):
    """Needs Music installed, and a card with songs longer than a few seconds."""
    board.swipe("up")
    if not board.ui(text="Music").exists():
        board.swipe("back")
        pytest.skip("Music isn't installed")
    board.ui(text="Music").scroll_into_view().tap()
    board.ui(text="Reading your card...").wait_gone()
    if board.ui(text="Try Again").exists():
        board.swipe("back")
        board.swipe("back")
        pytest.skip("no card with songs")
    board.ui(text="Music").wait()   # the list: nothing plays yet
    songs = [item for item in board.query() if item["role"] == "label" and item["h"] > 80]
    board.press(songs[-1]["x"] + 20, songs[-1]["y"] + 50)
    board.ui(text=PAUSE).wait()
    board.ui(text=VOLUME).tap()
    board.ui(name="home.volume").wait()
    board.ui(name="home.volume").wait_gone()   # by itself
    board.swipe("home")
    until(lambda: board.ask(">page?", r"@page (\S+)").group(1) == "face", 5, "the face")
    board.swipe("up")
    board.ui(text="Music").scroll_into_view().tap()
    board.ui(text=PAUSE).wait()   # still playing
    board.ui(text=PAUSE).tap()
    board.ui(text=PLAY).wait()
    board.swipe("home")
    until(lambda: board.ask(">page?", r"@page (\S+)").group(1) == "face", 5, "the face")
