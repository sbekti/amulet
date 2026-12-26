"""Bounce draws its own menus, so the console's words for the screen don't see them. The right button does what is lit: Continue or
Play, then Start, then Resume. Frames are drawn only while a level plays."""
import time

from charm import until

ROLL_S = 2
HELD_MS = 1000    # past the 0.5 s after which the right button is Muse's
QUIET_DB = 40     # a held turn that never gets this much louder isn't sent to Muse
WATCH_S = 1


def frames(board):
    return board.reply(">app.status", "app")["payload"]["frames"]


def plays(board):
    before = frames(board)
    time.sleep(WATCH_S)
    return frames(board) > before


def press(board, key):
    board.ask(f">key={key}", f"key {key} pressed")


def play(board, bounce):
    board.swipe("up")
    bounce.scroll_into_view().tap()
    until(lambda: board.reply(">app.status", "app")["payload"]["state"] == "running", 5, "Bounce")
    press(board, "talk")
    if not plays(board):     # the first game starts with how to play
        press(board, "talk")
    assert plays(board)


def test_a_game_waits(board):
    """Needs Bounce installed. It is left in the middle of a level."""
    bounce = board.ui(text="Bounce")
    play(board, bounce)
    width, height = board.size
    side, low = width - 20, height * 2 // 3
    board.press(side, low, side, low, ROLL_S * 1000, settle=False)   # rolls right
    press(board, "talk")                                             # jumps
    assert plays(board)
    press(board, "aux")
    until(lambda: not plays(board), 5, "the pause")
    press(board, "talk")
    assert plays(board)
    board.ask(f">ptt.minrise={QUIET_DB}", "@ptt.minrise")
    try:
        board.ask(f">key=talk,{HELD_MS}", "key talk released")       # Muse's face covers it
        until(lambda: not plays(board), 5, "the pause under Muse")
        press(board, "aux")                                          # and gives it back, paused
    finally:
        board.ask(">ptt.minrise=0", "@ptt.minrise")
    assert not plays(board)
    press(board, "talk")
    assert plays(board)
    press(board, "power")                                            # Home, and back
    until(lambda: board.page() == "face", 5, "Home")
    play(board, bounce)
    press(board, "power")
    until(lambda: board.page() == "face", 5, "Home")
