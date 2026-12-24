def test_open_from_apps_and_go_back(board):
    board.swipe("up")
    board.ui(text="Activity").scroll_into_view().tap()
    board.ui(text="Activity Monitor").wait()
    board.ui(text="CPU 1").wait()
    board.ui(text="-").wait_gone()   # each core's share, from the second reading on
    board.swipe("back")
    board.ui(text="Activity Monitor").wait_gone()
    board.ui(text="Activity").wait()   # the apps, where they were
    board.swipe("back")
    assert board.ask(">page?", r"@page (\S+)\r?\n").group(1) == "face"
