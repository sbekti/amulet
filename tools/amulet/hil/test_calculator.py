from fixtures import ADD, MULTIPLY


def test_a_sum_and_its_tips(board):
    calculator = board.ui(text="Calculator")
    board.swipe("up")
    calculator.scroll_into_view().tap()
    for key in ("AC", "2", ADD, "3", MULTIPLY, "4", "="):
        board.ui(text=key).tap()
    board.ui(text="14").wait()
    board.swipe("back")   # starts on a key, which must not type
    calculator.scroll_into_view().tap()
    board.ui(text="14").wait()
    board.swipe("next")
    board.ui(text="Tip on 14.00").wait()
    board.ui(text=ADD).tap()
    board.ui(text="8.40").wait()   # 20 %, each of two
    board.swipe("back")
    board.ui(text="AC").tap()
    board.swipe("back")
    calculator.scroll_into_view()
    board.swipe("back")
    calculator.wait_gone()
