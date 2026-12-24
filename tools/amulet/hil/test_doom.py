"""Doom, alone on the screen: LVGL is paused, so the console's words for the screen don't answer while it runs."""
import time

from charm import until

PLAY_S = 6
SLACK = 4096   # Wi-Fi's and Bluetooth's buffers come and go


def free_memory(board):
    internal = board.ask(">tasks", r"@heap internal (\d+) ")
    psram = board.expect(r"@heap psram (\d+) ", 5)
    return int(internal.group(1)), int(psram.group(1))


def play(board):
    board.swipe("up")
    board.ui(text="Doom").scroll_into_view().tap()
    time.sleep(PLAY_S)
    for _ in range(4):
        board.ask(">key=talk,120", "key talk released")   # the menu and its first choices, or shots
    board.ask(">key=power", "key power pressed")        # the menu
    board.ask(">key=power,hold", "key power,hold pressed")
    board.expect(r"native: \d+ flash writes while it ran", 5)
    until(lambda: board.page() == "face", 5, "Home")


def test_doom_leaves_nothing_behind(board):
    """Needs Doom installed, opened once before. Holding the middle button leaves it, and its memory comes back."""
    play(board)
    before = free_memory(board)
    play(board)
    until(lambda: all(now > was - SLACK for now, was in zip(free_memory(board), before)), 5, "the memory Doom had")
