def test_check_installed_version_and_keep_it(board):
    installed = board.status()["device"]["fw"]
    board.open_settings()
    system = board.ui(text="System").scroll_into_view()
    system.tap()
    board.ui(text="Software Update").scroll_into_view().tap()
    board.ui(text="Check for Update").wait()
    board.ui(text=installed).wait()

    if board.ui(text="Previous Version").exists():
        board.ui(text="Previous Version").tap()
        board.ui(text="Switch Version?").wait()
        board.ui(text="Cancel").tap()
        board.ui(text=installed).wait()
        assert board.status()["device"]["fw"] == installed

    board.swipe("back")
    board.ui(text="Software Update").wait()
    board.swipe("back")
    assert system.exists(), "Settings lost the scroll position"
