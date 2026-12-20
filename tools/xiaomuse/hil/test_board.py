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
RENDER_S = 1.0   # a page switch is drawn on the UI task's next frames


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
    board.go("face")
    shots = {"face": board.shot("face")}
    board.go("quick")
    shots["quick"] = board.shot("quick")
    board.go("face")
    board.ask(">app.launcher", "@app ")
    time.sleep(RENDER_S)
    try:
        shots["launcher"] = board.shot("launcher")
    finally:
        board.ask(">app.stop", "@app ")
        time.sleep(RENDER_S)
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
    deadline = time.monotonic() + sleep_s + 15
    while board.screen() != "asleep":
        assert time.monotonic() < deadline, f"still awake {sleep_s + 15} s after the last wake"
        time.sleep(2)
    board.ask(">key=aux", "key aux pressed")
    time.sleep(RENDER_S)
    assert board.screen() == "awake"


def test_network_pages(board):
    from fixtures import CLOSE, SWIPE_RIGHT
    from test_apps import drag, page

    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    board.go("settings/wifi")
    try:
        board.tap("set.wifi.add")
        time.sleep(RENDER_S)
        assert page(board) == "settings/add"
        board.shot("wifi-add")
        drag(board, *SWIPE_RIGHT)
        assert page(board) == "settings/wifi"
        board.tap("set.wifi.saved")
        time.sleep(RENDER_S)
        assert page(board) == "settings/saved"
        board.shot("wifi-saved")
        board.press_text(board.status()["device"]["wifi"]["ssid"])   # the network it's on
        time.sleep(RENDER_S)
        assert page(board) == "settings/network"
        board.shot("wifi-details")
        board.press_text("Change password")
        time.sleep(RENDER_S)
        assert page(board) == "settings/text"
        board.shot("text-password")
        board.press_text(CLOSE)
        time.sleep(RENDER_S)
        for name in ("proxy", "forget"):
            board.ask(">wake", "@wake")
            board.tap(f"set.wifi.{name}")
            time.sleep(RENDER_S)
            assert page(board) == ("settings/proxy" if name == "proxy" else "settings/confirm")
            if name == "forget":
                board.shot("wifi-forget")
            drag(board, *SWIPE_RIGHT)
            assert page(board) == "settings/network"
    finally:
        board.go("face")


def test_text_entry(board):
    from fixtures import CLOSE, SWIPE_UP, scroll_to
    from test_apps import drag, page

    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    board.go("settings/wifi")
    try:
        board.tap("set.wifi.add")
        time.sleep(RENDER_S)
        board.press(*scroll_to(board.find, lambda: drag(board, *SWIPE_UP), "Other network..."))   # under those nearby
        time.sleep(RENDER_S)
        assert page(board) == "settings/text"
        board.shot("text-empty")
        for key in ("q", "1#", "~", "abc", "ABC", "Q"):   # each page, by its keys' text
            board.press_text(key)
        board.shot("text-typed")
        assert board.find("q~Q"), "the field doesn't show what was typed"
        board.press_text(CLOSE)   # back, with nothing saved
        time.sleep(RENDER_S)
        assert page(board) == "settings/add"
    finally:
        board.go("face")


def test_pairing_question(board):
    from fixtures import CHECK, CLOSE

    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    try:
        for answer in (CLOSE, CHECK):   # the bench's taps count as a person's in a bench build (MUSE_NO_PERSON)
            board.ask(">pair.demo=123456", "@pair.demo ok")
            time.sleep(RENDER_S)
            assert board.find("123456")
            board.shot("pairing")
            board.press_text(answer)
            time.sleep(RENDER_S)
            assert not board.find("123456")
    finally:
        board.ask(">pair.demo=0", "@pair.demo ok")


def test_date_time(board):
    from fixtures import CHECK, PICKER_UP, SWIPE_RIGHT, SWIPE_UP, scroll_to
    from test_apps import drag, page

    def open_row(text, expected):
        board.press(*scroll_to(board.find, lambda: drag(board, *SWIPE_UP), text))
        time.sleep(RENDER_S)
        assert page(board) == f"settings/{expected}"

    def by_hand():
        return board.find("Set by hand")

    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    board.go("settings/datetime")
    time.sleep(RENDER_S)
    if by_hand():
        pytest.skip("the owner sets the clock by hand")
    try:
        board.shot("datetime")
        today = time.strftime("%a, %b %-d, %Y")   # this host is in the watch's time zone
        board.press(*scroll_to(board.find, lambda: drag(board, *SWIPE_UP), today))   # automatic: nothing to set
        time.sleep(RENDER_S)
        assert page(board) == "settings/datetime"
        open_row("Time Zone", "timezone")
        board.shot("datetime-zones")
        open_row("Asia", "cities")
        board.shot("datetime-cities")
        drag(board, *SWIPE_RIGHT)
        assert page(board) == "settings/timezone"
        board.go("settings/datetime")
        open_row("Sync From", "syncfrom")
        board.shot("datetime-sync")
        board.go("settings/datetime")
        board.press_text("Automatic")
        time.sleep(RENDER_S)
        assert by_hand() and not board.find("Sync From")
        board.shot("datetime-by-hand")
        for row, column in (("Date", "Day"), ("Time", "Minute")):
            open_row(row, "picker")
            drag(board, *PICKER_UP)
            assert board.find(column)
            time.sleep(1)   # it settles on an option
            board.shot(f"datetime-pick-{row.lower()}")
            board.press_text(CHECK)
            time.sleep(RENDER_S)
            assert page(board) == "settings/datetime"
        board.shot("datetime-set")
        assert not board.find(today)
    finally:
        board.go("settings/datetime")
        time.sleep(RENDER_S)
        if by_hand():
            board.press_text("Automatic")
        board.go("face")


def test_device_name(board):
    from fixtures import BACKSPACE, DONE

    board.ask(">wake", "@wake")
    time.sleep(RENDER_S)
    board.go("settings/bluetooth")

    def edit(*keys):
        board.press_text("Name")
        time.sleep(RENDER_S)
        for key in keys:
            board.press_text(key)
        board.shot("device-name")
        board.press_text(DONE)
        time.sleep(RENDER_S)

    try:
        board.shot("settings-bluetooth")
        advertised = board.status()["device"]["name"]
        if not board.find(advertised):
            pytest.skip("the watch has a name of its own")
        edit("q", "q")
        assert board.find("qq")
        edit(BACKSPACE, BACKSPACE)
        assert board.find(advertised)
    finally:
        board.go("face")


def test_motion_level_reopens(board):
    from fixtures import SWIPE_RIGHT, SWIPE_UP, scroll_to
    from test_apps import drag, page

    board.ask(">wake", "@wake")
    board.go("settings/display")
    try:
        board.press(*scroll_to(board.find, lambda: drag(board, *SWIPE_UP), "Gestures"))
        for _ in range(5):
            board.press_text("Calibrate motion")
            assert page(board) == "settings/motion"
            drag(board, *SWIPE_RIGHT)
            assert page(board) == "settings/gestures"
    finally:
        board.go("face")
