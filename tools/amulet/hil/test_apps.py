"""The apps' order is the owner's: hold an app, choose Move, tap the app whose place it takes."""
import pytest

from charm import until

SAVED_S = 5   # the grid shows a move at once, and the store writes it after


def names(board):
    return [app["name"] for app in board.reply(">app.list", "app")["payload"]["apps"]]


def start_moving(board, name):
    board.ui(text=name).scroll_into_view().hold()
    board.ui(text="Move").tap()
    board.ui(text=f"Move {name}").wait()


def test_move_an_app_and_back(board):
    before = names(board)
    if len(before) < 2:
        pytest.skip("needs two apps")
    first, second = before[:2]
    board.swipe("up")
    board.ui(text=first).hold()
    board.ui(text="Remove").wait()
    board.swipe("back")

    title = board.ui(text=f"Move {first}")
    start_moving(board, first)
    board.swipe("back")
    title.wait_gone()
    start_moving(board, first)
    board.ask(">key=aux", "key aux pressed")
    title.wait_gone()
    assert names(board) == before

    start_moving(board, first)
    board.ui(text=second).tap()
    title.wait_gone()
    try:
        until(lambda: names(board) == [second, first, *before[2:]], SAVED_S, "the new order saved")
        assert board.ui(text=second).wait()["x"] < board.ui(text=first).wait()["x"]
    finally:
        start_moving(board, first)
        board.ui(text=second).tap()
        title.wait_gone()
    until(lambda: names(board) == before, SAVED_S, "the old order saved")
    board.swipe("home")
