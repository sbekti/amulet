import pytest

from charm import until

LEAST_KB = 512   # what an app gets at worst (BUDGET_MIN_BYTES, muse_apps.c)
ICON_KB = 8      # more than any icon takes: with that much left, none was refused


@pytest.fixture
def sampler(board):
    """Sampler, open: the owner's private build too, whose pads can be any, in any order."""
    cell = board.ui(text="Sampler")
    board.swipe("up")
    cell.scroll_into_view().tap()
    until(lambda: status(board)["state"] == "running", 5, "Sampler running")
    board.idle()
    yield
    board.swipe("back")
    cell.wait()
    board.swipe("back")
    cell.wait_gone()


def status(board):
    return board.reply(">app.status", "app")["payload"]


def first_pads(board):
    """The names on the first row, from the left."""
    title = board.ui(text="Sampler").wait()
    pads = [i for i in board.query() if i.get("text") and i["y"] > title["y"] + title["h"]]
    return [i["text"] for i in sorted(pads, key=lambda i: (i["y"], i["x"]))[:2]]


def test_pads_play_and_stop(board, sampler):
    assert status(board)["peak_kb"] + ICON_KB <= LEAST_KB, "with little memory free, pads would open without their icons"
    first, second = first_pads(board)
    board.ui(text=first).tap()
    board.ui(text=second).tap()   # cuts in
    board.ask(">key=talk", "key talk pressed")   # stops it
    board.ui(text=first).tap()    # leaving stops it too


def test_a_held_pad_moves(board, sampler):
    first, second = before = first_pads(board)
    board.ui(text=first).hold()
    board.ui(text=f"Move {first}").wait()
    board.swipe("back")   # gives up
    assert first_pads(board) == before

    def swap():
        board.ui(text=first).hold()
        board.ui(text=second).tap()

    swap()
    try:
        assert first_pads(board) == [second, first]
    finally:
        if first_pads(board) != before:   # as the owner has them
            swap()
    assert first_pads(board) == before
