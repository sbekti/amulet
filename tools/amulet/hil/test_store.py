DOWNLOAD_S = 35   # muse_apps_online.c gives a download 30 s


def test_browse_the_app_store(board):
    board.swipe("up")
    board.ui(text="App Store").scroll_into_view().tap()
    board.ui(text="Pomodoro").wait(DOWNLOAD_S)
    board.ui(text="Pomodoro").scroll_into_view().tap()
    board.ui(text="Focus for 25 minutes, then take a break.").wait()
    board.ui(text="Open").scroll_into_view()   # installed, whether or not it has an update
    board.swipe("back")
    board.ui(text="App Store").wait()
    board.swipe("back")
    board.ui(text="Settings").scroll_into_view()
    board.swipe("home")
    assert board.ask(">page?", r"@page (\S+)\r?\n").group(1) == "face"
