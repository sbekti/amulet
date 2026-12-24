import re

import pytest

from charm import until

RESTART_S = 30


@pytest.mark.usb   # there is no Wi-Fi while it listens
def test_spectrum_listens_and_gives_the_radio_back(board):
    """Needs Spectrum installed, and any Wi-Fi network in reach."""
    board.swipe("up")
    board.ui(text="Spectrum").scroll_into_view().tap()
    if board.ui(text="Start").exists():   # the first time
        board.ui(text="Start").tap()
    board.await_restart()
    until(lambda: board.ui(text="10 s ago").exists(), RESTART_S, "Spectrum after the restart")
    until(lambda: any(re.fullmatch(r"[1-9]\d* dB", i["text"]) and i["y"] < 60 for i in board.query()), 5, "a signal")
    board.swipe("next")
    board.ui(text="Often").wait()
    board.swipe("next")
    until(lambda: any(i["text"] in ("Use channel 1", "Use channel 6", "Use channel 11") for i in board.query()), 15, "the clearest channel")
    board.ui(text="Zigbee").tap()
    until(lambda: any(i["text"].startswith("Use channel ") for i in board.query()), 5, "a Zigbee channel")
    board.swipe("home", settle=False)
    board.await_restart()
    until(lambda: board.status()["device"]["wifi"]["state"] == "connected", 2 * RESTART_S, "Wi-Fi after closing it")
