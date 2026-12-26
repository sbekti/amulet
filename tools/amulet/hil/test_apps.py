"""The apps' order is the owner's: hold an app, choose Move, tap the app whose place it takes."""
import time

import pytest

from charm import until

REST_S = 0.5   # REST_MS in muse_apps_grid.c: sooner than that, a drag down is another flick through the grid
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
    board.ui(text="Remove").scroll_into_view()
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


def test_a_pull_down_closes_the_apps_only_from_their_top(board):
    first = board.ui(text=names(board)[0])
    w, h = board.size
    board.swipe("up")
    top = first.wait()["y"]
    board.press(w // 2, h // 3, w // 2, h // 3 + 60, 300)   # too short
    assert first.wait()["y"] == top

    board.scroll("up")
    if first.exists() and first.wait()["y"] == top:
        pytest.skip("needs more apps than a screen holds")
    time.sleep(REST_S)
    board.swipe("pull")   # it began lower: this only scrolls
    assert first.wait()["y"] == top

    board.swipe("down")   # from the edge: Quick Settings
    board.ui(name="quick.settings").wait()
    board.swipe("up")
    assert first.wait()["y"] == top

    time.sleep(REST_S)
    board.swipe("pull")
    first.wait_gone()
