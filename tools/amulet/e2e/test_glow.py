"""The glow around the edge while the microphone is on. Nothing is recorded: its bench word turns it on."""
import re
import time

import pytest

from conftest import ROOT

LEVEL_MS = 20    # esp32/tests/speech_levels.h
SEND_S = 0.04    # how often the voice's level goes to the charm
SPEECH_S = 6
STARTS_S = 1     # the light fades in
GLOW_FPS = 45    # 55 as a rule
AVATAR_FPS = 23  # it moves at 25
LISTS_FPS = 25   # LVGL draws the edge of a long list each time


@pytest.fixture
def speech():
    levels = (ROOT / "esp32/tests/speech_levels.h").read_text().split("{", 1)[1]
    return [int(level) * 100 // 255 for level in re.findall(r"\d+", levels)]


@pytest.fixture
def glow(board, slides):
    board.ask(">ring=1", "@ring 1")
    yield
    board.ask(">ring=0", "@ring 0")


def speak(board, speech) -> dict:
    """The frame meter's report over some seconds of a real voice."""
    time.sleep(STARTS_S)
    before = board.reply(">fps", "fps")
    start = time.monotonic()
    while (passed := time.monotonic() - start) < SPEECH_S:
        board.send(f">ring.level={speech[int(passed * 1000 / LEVEL_MS) % len(speech)]}")
        time.sleep(SEND_S)
    report = board.reply(">fps", "fps")
    report["glow_fps"] = report["glow"] / (time.monotonic() - start)
    print(report)
    assert (report["lost"], report["mic_lost"]) == (before["lost"], before["mic_lost"])
    return report


def test_the_glow_follows_a_voice_beside_the_avatar(board, glow, speech):
    report = speak(board, speech)
    assert report["glow_fps"] >= GLOW_FPS and report["fps"] >= AVATAR_FPS


def test_the_glow_shows_over_a_list(board, glow, speech):
    board.go("settings")
    report = speak(board, speech)
    assert max(report["glow_fps"], report["fps"]) >= LISTS_FPS
