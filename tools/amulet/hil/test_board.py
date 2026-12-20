"""Baseline checks of a dev build on the board, in run order: the boot comes first."""
import re
import time

import pytest

from fixtures import BACKSPACE, CHECK, CLOSE, DONE
from test_apps import page
from charm import until

PANIC = r"Guru Meditation|abort\(\) was called|Backtrace:|assert failed"
ROM_RESET = r"rst:0x[0-9a-f]+ \("   # the ROM's first line after any reset
# link.register needs one 16 KiB DMA-capable block, or the tunnel never comes up.
DMA_LARGEST_FLOOR = 16 * 1024
# The lowest internal free since boot: 17 KiB measured after the PSRAM move; 0 starved the link before it.
INT_MIN_FLOOR = 8 * 1024
SETTINGS_PAGES = ("home", "wifi", "sound", "display", "battery", "about")


def test_boot_is_clean(board):
    board.send(">restart")
    log = board.log_until(ROM_RESET, 15)
    for mark in ("Muse Gadget starting", "muse_ui: UI up", "muse_audio: audio ready", r"hb t=\d+s .*ws=up raw=up"):
        log += board.log_until(mark, 90)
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
    board.go("face")
    shots = {"face": board.shot("face")}
    board.go("quick")
    shots["quick"] = board.shot("quick")
    board.go("face")
    board.ask(">app.launcher", "@app ")
    board.idle()
    try:
        shots["launcher"] = board.shot("launcher")
    finally:
        board.ask(">app.stop", "@app ")
        board.idle()
    for page in SETTINGS_PAGES:
        board.go("settings" if page == "home" else f"settings/{page}")
        shots[page] = board.shot(f"settings-{page}")
    board.go("face")
    same = [(a, b) for a in shots for b in shots if a < b and shots[a] == shots[b]]
    assert not same, f"pages that look the same: {same}"


def test_sleep_then_a_key_wakes(board):
    sleep_s = board.status()["device"]["sleep"]
    if not sleep_s:
        pytest.skip("auto-sleep is off in Settings")
    board.ask(">wake", "@wake")
    assert board.screen() == "awake"
    until(lambda: board.screen() == "asleep", sleep_s + 15, "the screen sleeping", every=2)
    board.ask(">key=aux", "key aux pressed")
    until(lambda: board.screen() == "awake", 3, "the key waking the screen")


def test_network_pages(board):
    board.ask(">wake", "@wake")
    board.go("settings/wifi")
    try:
        board.tap("set.wifi.add")
        assert page(board) == "settings/add"
        board.shot("wifi-add")
        board.swipe("back")
        assert page(board) == "settings/wifi"
        board.tap("set.wifi.saved")
        assert page(board) == "settings/saved"
        board.shot("wifi-saved")
        board.ui(text=board.status()["device"]["wifi"]["ssid"]).tap()   # the network it's on
        assert page(board) == "settings/network"
        board.shot("wifi-details")
        board.ui(text="Change Password").tap()
        assert page(board) == "settings/text"
        board.shot("text-password")
        board.ui(text=CLOSE).tap()
        for name in ("proxy", "forget"):
            board.ask(">wake", "@wake")
            board.tap(f"set.wifi.{name}")
            assert page(board) == ("settings/proxy" if name == "proxy" else "settings/confirm")
            if name == "forget":
                board.shot("wifi-forget")
            board.swipe("back")
            assert page(board) == "settings/network"
    finally:
        board.go("face")


def test_text_entry(board):
    board.ask(">wake", "@wake")
    board.go("settings/wifi")
    try:
        board.tap("set.wifi.add")
        board.ui(text="Other Network").scroll_into_view().tap()   # under those nearby
        assert page(board) == "settings/text"
        board.shot("text-empty")
        for key in ("q", "1#", "~", "abc", "ABC", "Q"):   # each page, by its keys' text
            board.ui(text=key).tap()
        board.shot("text-typed")
        assert board.ui(text="q~Q").exists(), "the field doesn't show what was typed"
        board.ui(text=CLOSE).tap()   # back, with nothing saved
        assert page(board) == "settings/add"
    finally:
        board.go("face")


def test_pairing_question(board):
    board.ask(">wake", "@wake")
    try:
        for answer in (CLOSE, CHECK):   # the bench's taps count as a person's in a bench build (MUSE_NO_PERSON)
            board.ask(">pair.demo=123456", "@pair.demo ok")
            code = board.ui(text="123456")
            code.wait()
            board.shot("pairing")
            board.ui(text=answer).tap()
            code.wait_gone()
    finally:
        board.ask(">pair.demo=0", "@pair.demo ok")


def test_date_time(board):
    def open_row(text, expected):
        board.ui(text=text).scroll_into_view().tap()
        assert page(board) == f"settings/{expected}"

    by_hand = board.ui(text="Set by hand")
    board.ask(">wake", "@wake")
    board.go("settings/datetime")
    if by_hand.exists():
        pytest.skip("the owner sets the clock by hand")
    today = board.ui(text=time.strftime("%a, %b %-d, %Y"))   # this host is in the charm's time zone
    try:
        board.shot("datetime")
        today.scroll_into_view().tap()   # automatic: nothing to set
        assert page(board) == "settings/datetime"
        open_row("Time Zone", "timezone")
        board.shot("datetime-zones")
        open_row("Asia", "cities")
        board.shot("datetime-cities")
        board.swipe("back")
        assert page(board) == "settings/timezone"
        board.go("settings/datetime")
        open_row("Sync From", "syncfrom")
        board.shot("datetime-sync")
        board.go("settings/datetime")
        board.ui(text="Automatic").tap()
        assert by_hand.exists() and not board.ui(text="Sync From").exists()
        board.shot("datetime-by-hand")
        for row, column in (("Date", "Day"), ("Time", "Minute")):
            open_row(row, "picker")
            board.swipe("nudge")   # the middle column, on by an option or two
            board.ui(text=column).wait()
            board.shot(f"datetime-pick-{row.lower()}")
            board.ui(text=CHECK).tap()
            assert page(board) == "settings/datetime"
        board.shot("datetime-set")
        assert not today.exists()
    finally:
        board.go("settings/datetime")
        if by_hand.exists():
            board.ui(text="Automatic").tap()
        board.go("face")


def test_device_name(board):
    board.ask(">wake", "@wake")
    board.go("settings/bluetooth")

    def edit(*keys):
        board.ui(text="Name").tap()
        for key in keys:
            board.ui(text=key).tap()
        board.shot("device-name")
        board.ui(text=DONE).tap()

    try:
        board.shot("settings-bluetooth")
        advertised = board.status()["device"]["name"]
        if not board.ui(text=advertised).exists():
            pytest.skip("the charm has a name of its own")
        edit("q", "q")
        board.ui(text="qq").wait()
        edit(BACKSPACE, BACKSPACE)
        board.ui(text=advertised).wait()
    finally:
        board.go("face")


def test_motion_level_reopens(board):
    board.ask(">wake", "@wake")
    board.go("settings/display")
    try:
        board.ui(text="Gestures").scroll_into_view().tap()
        for _ in range(5):
            board.ui(text="Calibrate Motion").tap()
            assert page(board) == "settings/motion"
            board.swipe("back")
            assert page(board) == "settings/gestures"
    finally:
        board.go("face")
