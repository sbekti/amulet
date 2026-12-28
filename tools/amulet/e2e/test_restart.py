"""What a restart keeps, and what takes the network away. All need the cable."""
import re

import pytest

import passcode
from charm import until
from fixtures import DONE

PANIC = r"Guru Meditation|abort\(\) was called|Backtrace:|assert failed"
ONLINE_S = 90
MISSING = "cafe2"   # a network that isn't there
SWITCH_S = 60       # 20 s to give up on it, as long to join the one before, and the scans between

pytestmark = pytest.mark.usb


def charging_current(board) -> int:
    board.go("settings/battery")
    board.ui(text="Battery Percentage").scroll_into_view()
    return next(int(m[1]) for item in board.query() if (m := re.fullmatch(r"Up to (\d+) mA", item["text"])))


def used_today(board) -> list[str]:
    """The last rows over Battery Saver. With the cable in, they stand still."""
    board.go("settings/battery")
    board.ui(text="Daily Usage").scroll_into_view()
    board.ui(text="Battery Saver").scroll_into_view()
    return [item["text"] for item in board.query() if re.fullmatch(r"\d+%|\d+ min|\d+ h.*|Nothing yet", item["text"])]


def choose_current(board, ma: int):
    now = charging_current(board)
    board.ui(text=f"Up to {now} mA").tap()   # "Charging" may also be the page's first line
    board.ui(text=f"{ma} mA").tap()
    board.swipe("back")


def test_a_restart_keeps_everything(board, no_passcode):
    before, device, current = board.owners(), board.status()["device"], charging_current(board)
    used = used_today(board)
    other = 300 if current == 100 else 100
    try:
        choose_current(board, other)
        board.send(">restart")
        log = board.log_until(board.ROM_RESET, 15)
        log += board.log_until(rf"charger: up to {other} mA", 30)
        log += board.log_until(r"hb t=\d+s .*ws=up raw=up", ONLINE_S)
        assert not re.search(PANIC, log) and len(re.findall(board.ROM_RESET, log)) == 1, "it restarted again"
        board.wake()
        passcode.set_code(board)   # the lock works before the screen has ever slept
        board.ask(">pass lock", "@pass on locked")
        passcode.unlock(board)
        after = board.status()["device"]
        assert after["fw"] == device["fw"] and after["wifi"]["ssid"] == device["wifi"]["ssid"]
        assert board.owners() == before and charging_current(board) == other
        assert used and used_today(board) == used
    finally:
        passcode.turn_off(board)   # a locked charm refuses Settings
        choose_current(board, current)


def test_a_failed_switch_goes_back_to_the_network(board):
    def on_network():
        wifi = board.status()["device"]["wifi"]
        return wifi["state"] == "connected" and wifi["ssid"] == ssid

    ssid = board.status()["device"]["wifi"]["ssid"]
    board.go("settings/wifi")
    until(lambda: not board.ui(text="Searching...").find(), 10, "the scan")   # the networks move the rest
    board.ui(text="Add Network").tap()
    for key in ("c", "a", "f", "e", "1#", "2"):
        board.ui(text=key).tap()
    board.ui(text=MISSING).wait()
    board.ui(text=DONE).tap()
    board.ui(text=DONE).tap()   # no password
    until(lambda: not on_network(), 10, "the charm leaving its network")
    until(on_network, SWITCH_S, "the charm going back to its network")
    board.go("settings/wifi")
    board.ui(text="Out of range").scroll_into_view()


def open_spectrum(board):
    if "spectrum" not in {app["id"] for app in board.apps()}:
        pytest.skip("Spectrum isn't installed")
    board.reply(">app.run=spectrum", "app")
    if board.ui(text="Start").exists():   # the first time
        board.ui(text="Start").tap()
    board.await_restart()
    board.ui(text="10 s ago").wait(30)


def close_spectrum(board):
    board.swipe("home", settle=False)
    board.await_restart()


def test_spectrum_listens_and_gives_the_radio_back(board):
    """Needs any Wi-Fi network in reach."""
    open_spectrum(board)
    until(lambda: any(re.fullmatch(r"[1-9]\d* dB", i["text"]) for i in board.query()), 5, "a signal")
    close_spectrum(board)
    until(board.online, ONLINE_S, "the charm online after closing it")


def test_spectrum_asks_for_no_passcode_unless_it_locks(board, no_passcode):
    passcode.set_code(board)
    open_spectrum(board)
    board.ask(">pass lock", "@pass on locked")
    passcode.unlock(board)
    board.ui(text="10 s ago").wait()
    close_spectrum(board)
    assert passcode.state(board).startswith("on unlocked")
