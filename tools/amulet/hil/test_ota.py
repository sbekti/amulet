def test_check_installed_version_and_keep_it(board):
    installed = board.status()["device"]["fw"]
    board.open_settings()
    system = board.ui(text="System").scroll_into_view()
    system.tap()
    board.ui(text="Software Update").scroll_into_view().tap()
    board.ui(text="Check for Update").wait()
    version = board.ui(text=f"{'Dev' if '+' in installed else 'Stable'} {installed}")
    version.wait()

    if any(item["text"].startswith("Switch to ") for item in board.query()):
        board.tap("set.update.switch")
        board.ui(text="Switch Version?").wait()
        board.ui(text="Cancel").tap()
        version.wait()
        assert board.status()["device"]["fw"] == installed

    board.swipe("back")
    board.ui(text="Software Update").wait()
    board.swipe("back")
    assert system.exists(), "Settings lost the scroll position"
