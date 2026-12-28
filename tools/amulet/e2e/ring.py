"""An alarm that rings, for the tests with a dark screen."""
import re
import time

from charm import until

ON = 1 << 24
RINGS_S = 130   # by itself, if the charm takes no time from a computer
AHEAD_S = 2   # how long before its minute the alarm waits
RING_S = 6   # RING_MS: from one sound to the next
ZONE_MIN = 15   # time zones are this far apart


def ring_asleep(board):
    """An alarm rings on a dark, muted charm. The charm's clock skips to just before it."""
    if board.user_settings()["speaker"]:
        board.send(">speaker=0")
        board.ui(name="home.volume").wait()
        board.close_card()
    clock = min((i for i in board.query() if re.fullmatch(r"\d?\d:\d\d", i["text"])), key=lambda i: i["y"])["text"]
    hour, minute = map(int, clock.split(":"))
    now = int(time.time()) // 60
    zone = round((hour * 60 + minute - now) / ZONE_MIN) * ZONE_MIN   # whichever minute the face shows
    rings = now + 2
    at = (rings + zone) % 720
    try:
        board.reply(f">alarms={at | ON},{at + 720 | ON}", "alarms")   # morning and evening: the charm may show 12 hours
        board.sleep()
        board.ask(f">clock={rings * 60 - AHEAD_S}", "@clock set")
        until(lambda: board.screen() == "awake", RINGS_S, "the alarm")
        board.ui(text="Snooze").wait()
        board.expect(r"an alarm rang at \d+ %", RING_S)   # written to the speaker, though muted
    finally:
        board.ask(f">clock={int(time.time())}", "@clock set")
