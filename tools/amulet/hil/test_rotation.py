"""Display > Rotation: Auto follows the accelerometer, and a fixed turn applies at once, without a restart.

`motion.accel=X,Y,Z` (muse_input.c) stands in for the sensor for 3 s, in the screen's upright frame
(muse_orient_core.h); `motion` reports `@motion.rotate {"auto":…,"turn":…}`. Each test puts Auto and the turn back.
"""
import json
import time

import pytest

from charm import until

EDGE_DOWN = {0: (0, 1000, 0), 1: (-1000, 0, 0), 2: (0, -1000, 0), 3: (1000, 0, 0)}
HOLD_S = 0.6   # past MUSE_ORIENT_HOLD_MS, at the input task's 100 ms polls


def rotation(board) -> dict:
    return json.loads(board.ask(">motion", r"@motion\.rotate (\{.*\})\r?\n").group(1))


def tilt(board, x: int, y: int, z: int):
    board.ask(f">motion.accel={x},{y},{z}", r"@motion\.accel ")
    time.sleep(HOLD_S)


def choose(board, row: str):
    board.ask(">wake", "mg.bench: wake:")
    board.go("settings/display")
    board.tap("set.rotation")
    board.tap(f"set.rot.{row}")


@pytest.fixture
def kept_rotation(board):
    before = rotation(board)
    yield board
    tilt(board, 0, 0, 1000)   # face up: a face-down tilt muted the sound (Flip to Mute) until the charm turns over
    until(lambda: '"quiet":false' in board.ask(">motion", r"@motion \{.*\}\r?\n").group(0), 5, "the sound back")
    choose(board, str(before["turn"]))
    if before["auto"]:
        tilt(board, *EDGE_DOWN[before["turn"]])  # replace the last injected tilt before enabling Auto
        board.tap("set.rot.auto")
    board.go("face")
    assert rotation(board) == before


def test_turn_sideways_lay_flat_and_lock_orientation(kept_rotation):
    board = kept_rotation
    board.open_settings()
    board.ui(text="Display").scroll_into_view().tap()
    board.ui(text="Rotation").scroll_into_view().tap()
    board.tap("set.rot.auto")
    tilt(board, *EDGE_DOWN[1])
    assert rotation(board) == {"auto": True, "turn": 1}
    tilt(board, 0, 0, 1000)
    assert rotation(board) == {"auto": True, "turn": 1}
    board.tap("set.rot.2")
    tilt(board, *EDGE_DOWN[0])
    assert rotation(board) == {"auto": False, "turn": 2}
