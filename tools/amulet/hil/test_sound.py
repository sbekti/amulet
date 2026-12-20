VOLUME_UP = "\ue050"
VOLUME_OFF = "\ue04f"


def test_speaker_setting_survives_closing_the_panel(board):
    before = board.user_settings()["speaker"]
    original = VOLUME_UP if before else VOLUME_OFF
    speaker = board.ui(name="quick.speaker")
    board.swipe("down")
    try:
        assert speaker.wait()["text"] == original
        speaker.tap()
        board.swipe("up")
        board.swipe("down")
        assert speaker.wait()["text"] == (VOLUME_OFF if before else VOLUME_UP)
        assert board.user_settings()["speaker"] != before
        speaker.tap()
        assert speaker.wait()["text"] == original
        board.swipe("up")
    finally:
        if board.user_settings()["speaker"] != before:
            board.ask(f">speaker={int(before)}", rf"cmd speaker={int(before)} -> ok")
