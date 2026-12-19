"""Check the meter preview without changing the installed app list."""
import time

import pytest

from fixtures import BUILD, temporary_app
from test_apps import app_line, drag, running


def test_meter_switches_provider(board):
    wasm = BUILD / "clawdmeter.wasm"
    if not wasm.exists():
        pytest.skip("xm app apps/clawdmeter/clawdmeter.c")
    with temporary_app(lambda line: app_line(board, line), "bench-meter", "Meter preview", wasm):
        board.ask(">wake", "@wake")
        assert app_line(board, ">app.run=bench-meter")["ok"]
        try:
            time.sleep(1)
            first = board.shot("meter-claude")
            board.press(390, 50)
            time.sleep(0.5)
            assert board.shot("meter-codex") != first
            drag(board, 40, 165, 390, 165)
            assert not running(board)
        finally:
            app_line(board, ">app.stop")
