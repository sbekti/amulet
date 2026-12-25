from charm import until

ANSWER_S = 15   # the address answers, or the charm gives up on it (muse_apps_online.c)


def test_both_accounts(board):
    board.swipe("up")
    board.ui(text="Clawdmeter").scroll_into_view().tap()
    until(lambda: any(board.ui(text=n).exists() for n in ("Claude", "Codex")), 5, "an account")
    board.ui(text="Getting your limits...").wait_gone(ANSWER_S)
    texts = {item["text"] for item in board.query()}
    assert texts & {"Weekly", "Enter Address", "Try Again", "No Wi-Fi", "Signed out"}, texts
    first = next(n for n in ("Claude", "Codex") if n in texts)   # by now the kept one: it opens on Claude
    board.ui(text=first).tap()
    board.ui(text="Codex" if first == "Claude" else "Claude").wait()
    if first == "Codex":
        board.swipe("next")
        board.ui(text="Codex").wait()
    board.swipe("next")   # the computer's page: always a way to the address
    board.ui(text="Computer").wait()
    until(lambda: any(board.ui(text=button).exists() for button in ("Change Address", "Change", "Enter Address")),
          ANSWER_S, "a button for the address")
    board.swipe("back")
    board.ui(text="Codex").wait()
    if first == "Claude":   # as it was: the app keeps the choice
        board.swipe("back")
        board.ui(text="Claude").wait()
    board.swipe("home")
    assert board.page() == "face"
