"""Bounce draws its own menus, so the console's words for the screen don't see them. The right button does what is lit: Continue or
Play, and then Resume. Frames are drawn only while a level plays: that shows what
stops a level, not how the ball moves, which tools/amulet/bounce/check.c does."""
import time

from charm import until

HELD_MS = 1000    # past the 0.5 s after which the right button is Muse's
QUIET_DB = 40     # a held turn that never gets this much louder isn't sent to Muse
WATCH_S = 1


def app(board):
    return board.reply(">app.status", "app")["payload"]


def plays(board):
    before = app(board)["frames"]
    time.sleep(WATCH_S)
    return app(board)["frames"] > before


def press(board, key):
    board.ask(f">key={key}", f"key {key} pressed")


def hold_right(board):
    board.ask(f">key=talk,{HELD_MS}", "key talk released")


def play(board, bounce):
    board.swipe("up")
    bounce.scroll_into_view().tap()
    until(lambda: app(board)["state"] == "running", 5, "Bounce")
    press(board, "talk")
    assert plays(board)


def go_home(board):
    press(board, "power")
    until(lambda: app(board)["state"] == "idle", 5, "Home")


def test_a_level_plays(board):
    """Needs Bounce installed. It plays the game that is saved there, so the ball only jumps where it is: a roll could cost the
    player's last life. It is left in the middle of a level."""
    bounce = board.ui(text="Bounce")
    muse = board.ui(text="Didn't catch that")                        # what its face says after a hold without a word
    play(board, bounce)
    try:
        board.ask(f">ptt.minrise={QUIET_DB}", "@ptt.minrise")
        hold_right(board)                                            # the level's
        assert plays(board) and not muse.exists()
        board.swipe("home", settle=False)                            # this too
        assert plays(board)
        board.ask(f">key=talk,{HELD_MS}", r"key talk,\d+ pressed")   # and a pause while it is held
        press(board, "aux")
        time.sleep(HELD_MS / 1000)
        assert not plays(board) and not muse.exists()
        hold_right(board)                                            # paused, it is Muse's as everywhere
        muse.wait()
        press(board, "aux")                                          # and gives the game back, paused
        assert not plays(board)
    finally:
        board.ask(">ptt.minrise=0", "@ptt.minrise")
    press(board, "talk")
    assert plays(board)
    board.swipe("down")                                              # Quick Settings, over the pause
    assert board.page() == "quick" and not plays(board)
    press(board, "aux")
    until(lambda: board.page() != "quick", 5, "the pause")
    press(board, "talk")
    assert plays(board)
    board.go("settings")                                             # no finger touched the bar this time
    assert not plays(board)
    press(board, "aux")
    until(lambda: board.page() != "settings", 5, "the pause")
    board.swipe("home")
    until(lambda: app(board)["state"] == "idle", 5, "Home")
    play(board, bounce)
    go_home(board)
