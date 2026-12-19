"""Check the meter preview without changing the installed app list."""
import time

import pytest

from fixtures import BUILD, SWIPE_RIGHT, temporary_app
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
            shown = "Claude" if board.find("Claude") else "Codex"   # the provider it remembers
            other = "Codex" if shown == "Claude" else "Claude"
            board.shot(f"meter-{shown.lower()}")
            board.press_text(shown)
            time.sleep(0.5)
            assert board.find(other), f"still on {shown}"
            board.shot(f"meter-{other.lower()}")
            drag(board, *SWIPE_RIGHT)
            assert not running(board)
        finally:
            app_line(board, ">app.stop")
