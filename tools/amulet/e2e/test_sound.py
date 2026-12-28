"""The speaker, the microphones and the card. Makes sounds. Recorder, Music and screenshots need a FAT32 card."""
import re
import time

import pytest

from charm import until
from fixtures import CHECK, DELETE, DONE, EDIT, FOLDER, FORWARD_10, NEXT, PAUSE, PLAY, VOLUME
from ring import ring_asleep

CARD_S = 10
DARK_S = 3
LEAST_KB = 512   # what an app gets at worst (BUDGET_MIN_BYTES, muse_apps.c)
ICON_KB = 8      # more than any icon takes: with that much left, none was refused


@pytest.fixture
def card(board):
    """A card that works, as Recorder finds it. Recorder stays open."""
    board.open_app("Recorder")
    board.ui(text="Reading your card...").wait_gone(CARD_S)
    if board.ui(text="Try Again").exists():
        pytest.skip("no FAT32 card")


@pytest.fixture
def recorder(board, card):
    yield
    board.wake()
    board.reply(">app.stop", "app")
    board.go("face")
    if board.ui(name="home.timer").exists():   # the test failed while it recorded
        board.ui(name="home.timer").tap()
        board.ui(text="Recording").wait(CARD_S)
        board.key("right")
        board.expect("saved after", CARD_S)


def record(board):
    board.key("right")
    board.ui(text="Recording").wait(CARD_S)


def lengths(board):
    """What the list has of each recording, however it is named."""
    return [item for item in board.query() if item["role"] == "button" and re.fullmatch(r"(\d\d:)?\d\d:\d\d", item["text"])]


def stop_and_open(board) -> set[str]:
    """Stops the recording and opens it from the list: that one or none, never the owner's. Returns the time it can show."""
    board.key("right")
    saved = board.expect(r"-(\d\d)(\d\d)\d\d(?:-\d+)?\.opus saved after (\d+) s, (\d+) ms lost", CARD_S)
    hour, minute, seconds, lost = map(int, saved.groups())
    assert seconds >= DARK_S and lost == 0
    times = {f"{hour:02}:{minute:02}", f"{hour % 12 or 12}:{minute:02} {'AM' if hour < 12 else 'PM'}"}
    ends = tuple(f" / {s // 60:02}:{s % 60:02}" for s in (seconds, seconds + 1))   # the list rounds
    board.ui(text="Recorder").wait()
    newest = min(until(lambda: lengths(board), CARD_S, "the list"), key=lambda item: item["y"])
    board.press(newest["x"], newest["y"])   # others can be as long
    board.ui(text=FORWARD_10).wait()
    shown = [item["text"] for item in board.query()]
    assert times & set(shown) and any(text.endswith(ends) for text in shown), shown
    board.ui(text=PAUSE).wait(CARD_S)                   # it plays
    return times


def stop_and_delete(board):
    times = stop_and_open(board)
    board.ui(text=DELETE).tap()
    board.ui(text=CHECK).tap()
    until(lambda: not times & {item["text"] for item in board.query() if item["role"] == "button"}, CARD_S, "it gone")


def test_a_recording_goes_on_in_the_dark(board, recorder):
    record(board)
    board.ui(text=PAUSE).tap()
    board.ui(text="Paused").wait()
    board.ui(text=PLAY).tap()
    board.ui(text="Recording").wait()
    board.close_app()
    board.ask(">key=talk", "key talk released")   # Muse needs the microphones too
    board.ui(text="OK").tap()
    board.sleep()
    time.sleep(DARK_S)
    board.wake()
    board.ui(name="home.timer").tap()
    board.ui(text="Recording").wait(CARD_S)
    stop_and_delete(board)


def test_a_recording_gets_a_name(board, recorder):
    record(board)
    time.sleep(DARK_S)
    times = stop_and_open(board)
    date = next(item["text"] for item in board.query() if re.fullmatch(r"[A-Z][a-z]{2} \d+", item["text"]))
    board.ui(text=EDIT).tap()
    for key in "test":
        board.ui(text=key).tap()
    board.ui(text=DONE).tap()
    newest = min(until(lambda: lengths(board), CARD_S, "the list again"), key=lambda item: item["y"])
    board.press(newest["x"], newest["y"])
    board.ui(text="test").wait()
    assert any(board.ui(text=f"{date}, {at}").exists() for at in times), "another recording"
    board.ui(text=DELETE).tap()
    board.ui(text=CHECK).tap()
    board.ui(text="test").wait_gone(CARD_S)


def test_an_alarm_rings_while_it_records(board, recorder):
    record(board)
    board.close_app()
    ring_asleep(board)
    board.ui(text="Stop").tap()
    board.ui(name="home.timer").tap()
    board.ui(text="Recording").wait(CARD_S)
    stop_and_delete(board)


def test_music_goes_on_at_home(board):
    """Needs songs longer than a few seconds, in folders or not."""
    def rows():
        """The list's folders and songs in view, top first. A folder's icon is beside its name."""
        items = sorted((i for i in board.query() if i["role"] == "button" and i["text"]), key=lambda i: i["y"])
        icons = [i["y"] + i["h"] // 2 for i in items if i["text"] == FOLDER]
        names = [i for i in items if len(i["text"]) > 1]
        folders = [i["text"] for i in names if any(abs(i["y"] + i["h"] // 2 - y) < 24 for y in icons)]
        return folders, [i["text"] for i in names if i["text"] not in folders]

    board.open_app("Music")
    board.ui(text="Reading your card...").wait_gone(CARD_S)
    if board.ui(text="Try Again").exists():
        pytest.skip("no card with songs")
    if board.ui(text=NEXT).exists():   # the last song's player
        board.key("left")
    for _ in range(4):   # into the last folder, until there are songs
        seen = None
        while not rows()[1] and rows() != seen:
            seen = rows()
            board.swipe("nudge")
        folders, songs = rows()
        if songs or not folders:
            break
        board.ui(text=folders[-1]).tap()
        until(lambda: rows() != (folders, songs), 5, "the folder")
    board.ui(text=songs[0]).tap()
    board.ui(text=NEXT).wait()
    if board.ui(text=PLAY).exists():   # that last song
        board.ui(text=PLAY).tap()
    board.ui(text=PAUSE).wait()
    board.ui(text=VOLUME).tap()
    board.ui(name="home.volume").wait()
    board.ui(name="home.volume").wait_gone()   # by itself
    board.close_app()
    board.ui(name="home.music").tap()
    board.ui(text=PAUSE).tap()
    board.ui(text=PLAY).wait()
    board.close_app()
    board.ui(name="home.music").wait_gone()


def test_sampler_plays_with_little_memory(board):
    """The owner's private build too, whose pads can be any, in any order."""
    board.open_app("Sampler")
    assert board.app()["peak_kb"] + ICON_KB <= LEAST_KB, "with little memory free, pads would open without their icons"
    title = board.ui(text="Sampler").wait()
    pads = sorted((i for i in board.query() if i["text"] and i["y"] > title["y"] + title["h"]), key=lambda i: (i["y"], i["x"]))
    assert len(pads) >= 2
    for pad in pads[:2]:   # the second cuts in
        board.ui(text=pad["text"]).tap()
        assert not board.ui(text="Muted").exists()
    board.key("right")     # stops it


def test_a_screenshot_of_an_app(board, card):
    """Leaves a picture on the card."""
    board.close_app()
    board.open_app("Pomodoro")
    board.ask(">key=screenshot", "key screenshot pressed")
    board.ui(text="Screenshot saved").wait()
    board.ui(text="Screenshot saved").wait_gone()
    assert board.app()["state"] == "running" and board.screen() == "awake"
    board.ui(text=PLAY).wait()   # neither button reached the app
