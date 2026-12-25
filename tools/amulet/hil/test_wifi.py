import pytest

from charm import until
from fixtures import CHECK, CLOSE

MISSING = "cafe2"   # a network that isn't there
SWITCH_S = 60       # 20 s to give up on it, as long to join the one before, and the scans between


def type_missing_name(board):
    connected = board.status()["device"]["wifi"]
    assert connected["state"] == "connected"
    board.open_settings()
    board.ui(text="Wi-Fi").tap()
    board.ui(text="Known Networks").wait(10)   # "Searching..." until the scan ends: the networks move the rest
    board.ui(text="Add Network").scroll_into_view().tap()
    for key in ("c", "a", "f", "e", "1#", "2"):
        board.ui(text=key).tap()
    board.ui(text=MISSING).wait()
    return connected["ssid"]


def on_network(board, ssid):
    wifi = board.status()["device"]["wifi"]
    return wifi["state"] == "connected" and wifi["ssid"] == ssid


def test_cancel_adding_a_network(board):
    ssid = type_missing_name(board)
    board.ui(text=CLOSE).tap()
    assert board.page() == "settings/wifi"
    assert on_network(board, ssid)


@pytest.mark.usb   # the Wi-Fi session ends with the network
def test_a_failed_switch_goes_back(board):
    ssid = type_missing_name(board)
    board.ui(text=CHECK).tap()
    board.ui(text=CHECK).tap()   # no password
    until(lambda: not on_network(board, ssid), 10, "the charm leaving its network")
    until(lambda: on_network(board, ssid), SWITCH_S, "the charm going back to its network")
    board.go("settings/wifi")
    board.ui(text="Out of range").scroll_into_view()
