"""An alarm that rings, for the tests with a dark screen."""
import re
import time

from charm import until

ON = 1 << 24
RINGS_S = 10
AHEAD_S = 2   # how long before its minute the alarm waits
RING_S = 6   # RING_MS: from one sound to the next


def ring_asleep(board):
    """An alarm for the next minute rings on a dark, muted charm. Its clock skips most of that minute."""
    if board.user_settings()["speaker"]:
        board.send(">speaker=0")
        board.ui(name="home.volume").wait()
        board.close_card()
    minute = int(time.time()) // 60 * 60 + 60
    try:
        board.ask(f">clock={minute}", "@clock set")   # its start: it mustn't end before the alarm is set
        board.idle()
        clock = min((i for i in board.query() if re.fullmatch(r"\d?\d:\d\d", i["text"])), key=lambda i: i["y"])["text"]
        hour, shown = map(int, clock.split(":"))
        at = (hour % 12 * 60 + shown + 1) % 720
        board.reply(f">alarms={at | ON},{at + 720 | ON}", "alarms")   # morning and evening: the charm may show 12 hours
        board.sleep()
        board.ask(f">clock={minute + 60 - AHEAD_S}", "@clock set")
        until(lambda: board.screen() == "awake", RINGS_S, "the alarm")
        board.ui(text="Snooze").wait()
        board.expect(r"an alarm rang at \d+ %", RING_S)   # written to the speaker, though muted
    finally:
        board.ask(f">clock={int(time.time())}", "@clock set")
