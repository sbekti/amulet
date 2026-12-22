import re

from charm import until


def test_open_from_apps_and_go_back(board):
    board.swipe("up")
    board.ui(text="Activity").scroll_into_view().tap()
    board.ui(text="Activity Monitor").wait()
    until(lambda: any(re.fullmatch(r"\d+%", item["text"]) for item in board.query()), 5, "a CPU reading")
    board.swipe("back")
    board.ui(text="Apps").wait()
    board.swipe("back")
    assert board.ask(">page?", r"@page (\S+)").group(1) == "face"
