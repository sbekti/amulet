"""Check the meter preview without changing the installed app list."""
import pytest

from fixtures import BUILD, temporary_app
from test_apps import app_line, run, running


def test_meter_switches_provider(board):
    wasm = BUILD / "clawdmeter.wasm"
    if not wasm.exists():
        pytest.skip("amulet app apps/clawdmeter/clawdmeter.c")
    with temporary_app(lambda line: app_line(board, line), "bench-meter", "Meter preview", wasm):
        board.ask(">wake", "@wake")
        run(board, "bench-meter")
        try:
            shown = "Claude" if board.ui(text="Claude").exists() else "Codex"   # the provider it remembers
            other = "Codex" if shown == "Claude" else "Claude"
            board.shot(f"meter-{shown.lower()}")
            board.ui(text=shown).tap()
            board.ui(text=other).wait()
            board.shot(f"meter-{other.lower()}")
            board.swipe("back")
            assert not running(board)
        finally:
            app_line(board, ">app.stop")
