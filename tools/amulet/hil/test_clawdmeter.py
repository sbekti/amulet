from charm import until

ANSWER_S = 15   # the address answers, or the charm gives up on it (muse_apps_online.c)


def test_both_accounts(board):
    board.swipe("up")
    board.ui(text="Clawdmeter").scroll_into_view().tap()
    first = until(lambda: next((n for n in ("Claude", "Codex") if board.ui(text=n).exists()), None), 5, "an account")
    board.ui(text="Getting your limits...").wait_gone(ANSWER_S)
    texts = {item["text"] for item in board.query()}
    assert texts & {"Weekly", "Enter Address", "Try Again", "No Wi-Fi", "Signed out"}, texts
    board.ui(text=first).tap()
    board.ui(text="Codex" if first == "Claude" else "Claude").wait()
    if first == "Claude":
        board.swipe("next")   # from Codex to the computer's page and back: always a way to the address
        board.ui(text="Computer").wait()
        until(lambda: board.ui(text="Change Address").exists() or board.ui(text="Address").exists() or
              board.ui(text="Enter Address").exists(), ANSWER_S, "a button for the address")
        board.swipe("back")
        board.ui(text="Codex").wait()
    board.swipe("back" if first == "Claude" else "next")
    board.ui(text=first).wait()   # as it was: the app keeps the choice
    board.swipe("home")
    assert board.page() == "face"
