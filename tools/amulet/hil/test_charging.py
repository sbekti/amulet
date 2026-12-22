import re

import pytest


@pytest.fixture
def current(board):
    """The chosen charging current, put back afterwards."""
    before = shown_current(board)
    yield before
    choose(board, before)


def shown_current(board):
    board.go("settings/battery")
    board.ui(text="Charging").scroll_into_view()
    return next(int(m[1]) for item in board.query() if (m := re.fullmatch(r"Up to (\d+) mA", item["text"])))


def choose(board, ma):
    board.go("settings/battery")
    board.ui(text="Charging").scroll_into_view().tap()
    board.ui(text=f"{ma} mA").scroll_into_view().tap()
    board.swipe("back")
    board.ui(text=f"Up to {ma} mA").scroll_into_view()


@pytest.mark.usb
def test_chosen_current_lasts_across_a_restart(board, current):
    ma = 300 if current == 100 else 100
    choose(board, ma)
    board.send(">restart")
    board.log_until(rf"charger: up to {ma} mA", 30)
    board.log_until(r"hb t=\d+s .*ws=up raw=up", 90)
    board.ask(">wake", "awake")
    assert shown_current(board) == ma
