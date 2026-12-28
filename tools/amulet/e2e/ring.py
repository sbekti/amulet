"""An alarm that rings, for the tests with a dark screen."""
import re

from charm import until

ON = 1 << 24
NEXT_MINUTE_S = 70
RING_S = 6   # RING_MS: from one sound to the next


def ring_asleep(board):
    """An alarm for the next minute rings on a dark, muted charm."""
    if board.user_settings()["speaker"]:
        board.send(">speaker=0")
        board.ui(name="home.volume").wait()   # its card takes the next press
        board.ui(name="home.volume").wait_gone(10)
    clock = min((i for i in board.query() if re.fullmatch(r"\d?\d:\d\d", i["text"])), key=lambda i: i["y"])["text"]
    hour, minute = map(int, clock.split(":"))
    at = (hour % 12 * 60 + minute + 1) % 720
    board.reply(f">alarms={at | ON},{at + 720 | ON}", "alarms")   # morning and evening: the charm may show 12 hours
    board.sleep()
    until(lambda: board.screen() == "awake", NEXT_MINUTE_S, "the alarm", every=1)
    board.ui(text="Snooze").wait()
    board.expect(r"an alarm rang at \d+ %", RING_S)   # written to the speaker, though muted
