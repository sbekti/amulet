from fixtures import CLOSE


def test_cancel_joining_a_hidden_network(board):
    connected = board.status()["device"]["wifi"]
    assert connected["state"] == "connected"
    board.open_settings()
    board.ui(text="Wi-Fi").tap()
    board.ui(text="Add Network").scroll_into_view().tap()
    board.ui(text="Scan Again").scroll_into_view()   # "Scanning..." until the networks are listed: they move the rest
    board.ui(text="Other Network").scroll_into_view().tap()
    for key in ("c", "a", "f", "e", "1#", "2"):
        board.ui(text=key).tap()
    board.ui(text="cafe2").wait()
    board.ui(text=CLOSE).tap()
    # A new scan can move Other Network below the fold after cancelling.
    assert board.ask(">page?", r"@page (\S+)\r?\n").group(1) == "settings/add"
    board.swipe("back")
    board.ui(text=connected["ssid"]).wait()
    wifi = board.status()["device"]["wifi"]
    assert wifi["state"] == "connected" and wifi["ssid"] == connected["ssid"]
