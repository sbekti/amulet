from charm import until

ADD, LIST, REMOVE = "\ue145", "\ue241", "\ue872"
START_S = 5


def test_a_city_on_the_map(board):
    """Works with and without the owner's own cities, and leaves them as they were."""
    city = board.ui(text="Reykjavik")
    board.swipe("up")
    board.ui(text="World Clock").scroll_into_view().tap()
    adds = [board.ui(text=ADD), board.ui(text="Add City")]   # on the map, or before the first city
    until(lambda: any(board.query(a.selector) for a in adds), START_S, "the app starting")
    next(a for a in adds if board.query(a.selector)).tap()
    board.ui(text="Atlantic").scroll_into_view().tap()
    city.scroll_into_view().tap()
    city.wait()                           # the map, which moved there
    board.ui(text=ADD).wait()
    board.press(240, 420, 312, 420, 250)  # along the bar
    board.ui(text=ADD).wait_gone()
    board.ui(text="Now").tap()            # it took the place of Add
    board.ui(text=ADD).wait()
    board.press(300, 250, 60, 250, 400)   # the map goes around
    board.press(60, 250, 300, 250, 400)
    board.ui(text=LIST).tap()
    city.scroll_into_view().tap()
    board.ui(text=REMOVE).tap()
    city.wait_gone()
    board.swipe("back")   # to the map
    board.ui(text=LIST).wait()
    board.swipe("back")   # from its edge, out of the app
    board.ui(text=LIST).wait_gone()
