LEAST_KB = 512   # what an app gets at worst (BUDGET_MIN_BYTES, muse_apps.c)
ICON_KB = 8      # more than any icon takes: with that much left, none was refused


def test_pads_play_and_stop(board):   # pads that the owner's private build has too
    sampler = board.ui(text="Sampler")
    board.swipe("up")
    sampler.scroll_into_view().tap()
    board.ui(text="DJ Horn").wait()
    peak = board.reply(">app.status", "app")["payload"]["peak_kb"]
    assert peak + ICON_KB <= LEAST_KB, "with little memory free, pads would open without their icons"
    board.ui(text="DJ Horn").tap()
    board.ui(text="Modem").tap()   # cuts in
    board.ask(">key=talk", "key talk pressed")   # stops it
    board.ui(text="Correct").scroll_into_view().tap()
    board.swipe("back")            # leaving stops it too
    sampler.wait()
    board.swipe("back")
    sampler.wait_gone()
