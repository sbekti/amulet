def test_pads_play_and_stop(board):   # pads that the owner's private build has too
    sampler = board.ui(text="Sampler")
    board.swipe("up")
    sampler.scroll_into_view().tap()
    board.ui(text="DJ Horn").tap()
    board.ui(text="Modem").tap()   # cuts in
    board.ask(">key=talk", "key talk pressed")   # stops it
    board.ui(text="Correct").scroll_into_view().tap()
    board.swipe("back")            # leaving stops it too
    sampler.wait()
    board.swipe("back")
    sampler.wait_gone()
