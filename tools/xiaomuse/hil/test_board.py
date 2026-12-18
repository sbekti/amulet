"""Baseline checks of a dev build on the board, in run order: the boot comes first."""
import re
import time

import pytest

PANIC = r"Guru Meditation|abort\(\) was called|Backtrace:|assert failed"
ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset
# link.register needs one 16 KiB DMA-capable block, or the tunnel never comes up.
DMA_LARGEST_FLOOR = 16 * 1024
# The lowest internal free since boot: 17 KiB measured after the PSRAM move; 0 starved the link before it.
INT_MIN_FLOOR = 8 * 1024
SETTINGS_PAGES = ("home", "wifi", "sound", "display", "battery", "about")
RENDER_S = 1.0   # a bench page switch is applied on the UI task's next frames


def test_boot_is_clean(board):
    board.send(">restart")
    log = board.expect(ROM_RESET, 15)[0]
    for mark in ("Muse Gadget starting", "muse_ui: UI up", "muse_audio: audio ready", r"hb t=\d+s .*ws=up raw=up"):
        log += board.expect(mark, 90)[0]
    assert not re.search(PANIC, log), "a panic during boot"
    assert len(re.findall(ROM_RESET, log)) == 1, "the board reset again during boot"


def test_heap_stays_above_the_floor(board):
    for _ in range(3):
        hb = board.heartbeat()
        assert hb["dma_largest"] >= DMA_LARGEST_FLOOR, hb
        assert hb["int_min"] >= INT_MIN_FLOOR, hb


def test_wifi_is_reported(board):
    device = board.status()["device"]
    assert device["wifi"]["state"] == "connected", device["wifi"]
    assert device["wifi"]["ssid"] and device["wifi"]["rssi"] < 0, device["wifi"]
    assert device["link"]["state"] == "Online", device["link"]


def test_settings_pages_open(board):
    board.ask(">wake", "@wake")
    board.send(">ui=face")
    time.sleep(RENDER_S)
    shots = {"face": board.shot("face")}
    for page in SETTINGS_PAGES:
        # Settings closes after 30 s without input. page= counts as input (ui.settings= doesn't), and presses
        # nothing: a press would land on whatever page is still showing.
        board.ask(">page=settings", "mg.bench: page settings")
        board.send(f">ui.settings={page}")
        time.sleep(RENDER_S)
        shots[page] = board.shot(f"settings-{page}")
    board.send(">ui=face")
    same = [(a, b) for a in shots for b in shots if a < b and shots[a] == shots[b]]
    assert not same, f"pages that look the same: {same}"


def test_sleep_then_a_key_wakes(board):
    sleep_s = board.status()["device"]["sleep"]
    if not sleep_s:
        pytest.skip("auto-sleep is off in Settings")
    board.ask(">wake", "@wake")
    assert board.screen() == "awake"
    deadline = time.monotonic() + sleep_s + 15
    while board.screen() != "asleep":
        assert time.monotonic() < deadline, f"still awake {sleep_s + 15} s after the last wake"
        time.sleep(2)
    board.ask(">key=aux", "key aux pressed")
    time.sleep(RENDER_S)
    assert board.screen() == "awake"
