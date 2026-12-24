REMOVE = "\ue872"


def test_a_city_at_another_hour(board):
    clock = board.ui(text="World Clock")
    city = board.ui(text="Reykjavik")
    board.swipe("up")
    clock.scroll_into_view().tap()
    board.ui(text="Add City").scroll_into_view().tap()
    board.ui(text="Atlantic").scroll_into_view().tap()
    city.scroll_into_view().tap()
    city.scroll_into_view().tap()
    now = board.ui(text="Now")
    assert not now.wait()["enabled"]
    board.press(240, 322, 285, 322, 250)   # along the bar
    assert now.wait()["enabled"]
    now.tap()
    assert not now.wait()["enabled"]
    board.ui(text=REMOVE).tap()
    city.wait_gone()
    board.swipe("back")
