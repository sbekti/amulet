from fixtures import ADD, MULTIPLY


def test_a_result_is_there_on_coming_back(board):
    calculator = board.ui(text="Calculator")
    board.swipe("up")
    calculator.scroll_into_view().tap()
    for key in ("AC", "2", ADD, "3", MULTIPLY, "4", "="):
        board.ui(text=key).tap()
    board.ui(text="14").wait()
    board.swipe("back")   # starts on a key, which must not type
    calculator.tap()
    board.ui(text="14").wait()
    board.ui(text="AC").tap()
    board.swipe("back")
    calculator.wait()
    board.swipe("back")
    calculator.wait_gone()
