import re

import pytest

PANIC = r"Guru Meditation|abort\(\) was called|Backtrace:|assert failed"
ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset
# link.register needs one 16 KiB DMA-capable block, or the tunnel never comes up.
DMA_LARGEST_FLOOR = 16 * 1024
# The lowest internal free since boot: 17 KiB measured after the PSRAM move; 0 starved the link before it.
INT_MIN_FLOOR = 8 * 1024


@pytest.mark.usb
def test_restart_reconnects_without_losing_settings(board):
    before = board.status()["device"]
    board.send(">restart")
    log = board.log_until(ROM_RESET, 15)
    for mark in ("Muse Gadget starting", "muse_ui: UI up", "muse_audio: audio ready", r"hb t=\d+s .*ws=up raw=up"):
        log += board.log_until(mark, 90)
    assert not re.search(PANIC, log), "a panic during boot"
    assert len(re.findall(ROM_RESET, log)) == 1, "the board reset again during boot"
    after = board.status()["device"]
    assert after["fw"] == before["fw"]
    assert after["wifi"]["ssid"] == before["wifi"]["ssid"]
    assert after["wifi"]["state"] == "connected"
    assert after["link"]["state"] == "Online"
    hb = board.heartbeat()
    assert hb["dma_largest"] >= DMA_LARGEST_FLOOR, hb
    assert hb["int_min"] >= INT_MIN_FLOOR, hb
