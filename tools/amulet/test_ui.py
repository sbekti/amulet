"""Compare deterministic Settings, App Store and app frames and query the labels that make each screen usable."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import tempfile
from threading import Timer

from bench.charm import Charm

TOOLS = Path(__file__).resolve().parent
BUILD = TOOLS.parents[1] / "esp32/simulator/build"
GOLDENS = TOOLS / "e2e/goldens"
SCENE_S = 60   # a harness that hangs is stopped
SETTINGS = {
    "settings": "Settings", "settings-charm": "Home Screen", "wifi": "Known Networks", "wifi-more": "Scan Again", "wifi-asleep": "Stay On While Asleep", "wifi-joining": "Connecting...", "wifi-failed": "Wrong password", "wifi-refused": "Wrong password",
    "wifi-off": "Advanced", "wifi-network": "Connect", "wifi-connected": "IP Address", "wifi-open": "None", "wifi-proxy": "SOCKS5", "page-advanced": "MAC Address", "page-saved": "Studio",
    "wifi-trust": "CA Fingerprint", "display": "Brightness",
    "developer": "Updates", "developer-pairing": "012 345", "developer-more": "Restart", "developer-sound": "6 dB", "history": "256 KB", "keyboard-shift": "Name", "keyboard-caps": "Name", "computer-address": "Computer Address",
    "reset": "Cancel", "reset-factory": "Hold to Erase (3 s)", "reset-pairing": "Hold to Erase (3 s)", "available": "Download & Install",
    "download": "Downloading 42%", "verify": "Verifying update...", "current": "Up to date",
    "failed": "Wi-Fi Settings", "activity": "31%", "activity-more": "Pomodoro, 108 KB",
    "activity-start": "CPU 1",
    "battery": "43 min ago", "battery-hot": "Charging slowly to stay cool", "battery-days": "Average", "battery-used": "Asleep", "battery-new": "Today",
    "battery-full": "Just now", "battery-low": "Last charged to 91%",
    "battery-saver": "Battery Saver", "alert": "Turn Off Saver", "crash": "OK", "plugged": "Charging slowly to stay cool", "plugged-full": "Fully charged", "plugged-in": "Plugged in",
    "standby": "21:41", "standby-full": "9:41", "standby-night": "23:41", "standby-widest": "10:30 AM", "standby-setting": "While Charging", "standby-look": "Red at Night", "quick": "Quick Settings", "quick-usb": "Quick Settings", "flashlight": "White", "flashlight-red": "Red", "flashlight-sos": "SOS", "quick-guest": "Quick Settings", "quick-volume": "Volume", "quick-brightness": "Brightness",
    "charging": "Maximum Current",
    "tailnet": "Off", "tailnet-connecting": "Connecting...", "tailnet-connected": "3 online",
    "tailnet-sign-in": "Sign In", "tailnet-refused": "Not approved", "tailnet-failed": "Can't connect",
    "tailnet-crowded": "Tailscale", "tailnet-more": "In 170 days", "tailnet-full": "Only 64 of 70 devices fit.",
    "tailnet-devices": "nas", "tailnet-networks": "192.168.100.0/24", "tailnet-dns": "corp.example.com",
    "passcode": "Enter Passcode", "passcode-choose": "Choose a Passcode", "passcode-wait": "Try again in 0:29", "passcode-forgot": "Hold to Erase (3 s)", "passcode-guest": "End Guest Mode", "passcode-guest-wait": "Try again in 0:29",
    "page-microphone": "Mic Level", "page-sound": "Volume", "page-passcode": "Guest Mode", "page-character": "Jolly", "avatar-remove": "Remove Avatar?", "page-bluetooth": "Phone", "page-system": "Software Update", "page-time": "Hour",
    "home-countdown": "12:34", "home-stopwatch": "1:02:03", "home-over": "Focus Done",
    "home-music": "Morning Light", "home-music-long": "A Song With a Very Long Title", "home-music-timer": "12:34",
}
APPS = {
    "apps": "App Store", "apps-many": "Notes", "apps-options": "Move", "apps-options-settings": "Home Swipe Right", "apps-move": "Move Sampler", "store": "Update available", "store-offline": "Wi-Fi Settings",
    "store-unreachable": "Try Again", "store-install": "Install",
    "store-installing": "Installing...", "store-failed": "Try Again", "store-update": "Update",
    "store-long": "Install", "store-newer": "Update Charm", "store-remove": "Remove App?",
    "store-updating-all": "Updating 2 of 3...", "store-update-stopped": "Wi-Fi Settings",
}
FACE = {"pair": "Confirm", "pair-code": "123456", "question": "Pasta", "guest-muse": "Muse Is Off", "guest-blocked": "Not Available",
        "recording-home": "12:34", "listening-home": "80", "alarm-rings": "Snooze", "alarm-battery": "OK"}
TIME_APPS = {
    "pomodoro": "Focus", "pomodoro-dim": "min", "timer": "Custom", "timer-custom": "sec", "timer-running": "Timer",
    "timer-paused": "Paused", "timer-over": "Time's Up", "timer-dim": "min", "stopwatch": "Start",
    "stopwatch-laps": "Reset", "stopwatch-reset": "Reset Laps?", "stopwatch-dim": "min", "stopwatch-hours": "Reset", "calculator": "1,234.5",
    "calculator-long": "-123,456,789,012", "calculator-tip": "Tip on 48.50", "calculator-tips": "Each",
    "calculator-tips-most": "9,600.00",
    "worldclock": "World Clock", "worldclock-more": "Add City", "worldclock-map": "Tokyo", "worldclock-map-shifted": "Here at 13:45", "worldclock-map-around": "Singapore", "worldclock-12h": "World Clock", "worldclock-new": "Add City", "worldclock-waiting": "The time isn't set yet. See Settings, Date & Time.",
    "worldclock-city": "Tokyo", "worldclock-shifted": "Now", "worldclock-regions": "Africa", "worldclock-add": "America",
    "alarm": "Weekdays", "alarm-more": "Add Alarm", "alarm-24h": "06:30", "alarm-new": "No alarms yet.", "alarm-one": "Delete",
    "alarm-time": "min", "alarm-time-24h": "min", "alarm-repeat": "Monday",
    "alarm-failed": "Not saved. Stop a timer or stopwatch, then try again.",
}
MUSIC = {
    "music": "Cafe del Mar", "music-current": "\ue037", "music-many": "First 100 of 130", "music-reading": "Reading your card...",
    "music-no-card": "Try Again", "music-empty": "Try Again", "music-player": "1 of 6", "music-paused": "\ue037",
    "music-long": "3 of 6", "music-folders": "02 - Middle", "music-elsewhere": "Second Album",
    "music-shuffled": "Another Song", "music-cover": "Another Song", "music-bars": "The Example Orchestra", "music-cover-white": "Another Song",
}
CLAWDMETER = {
    "clawdmeter": "25%", "clawdmeter-codex": "Used up", "clawdmeter-new": "Not started yet",
    "clawdmeter-week": "12%", "clawdmeter-old": "Updated 25m ago", "clawdmeter-dim": "40%",
    "clawdmeter-waits": "Needs you", "clawdmeter-connect": "Enter Address", "clawdmeter-unreachable": "Try Again",
    "clawdmeter-computer": "Change Address", "clawdmeter-computer-unreachable": "Try Again",
}
LEVEL = {
    "level": "5.4°", "level-far": "30.0°", "level-edge": "6.2°", "level-edge-steep": "41.0°", "level-edge-green": "0.2°", "level-zero": "0.0°",
    "level-failed": "No reading from the motion sensor. Restart the charm.",
}
SAMPLER = {"sampler": "DJ Horn", "sampler-playing": "Startup", "sampler-muted": "Muted", "sampler-end": "Whistle", "sampler-move": "Move Modem"}
RECORDER = {
    "recorder": "9:12 AM", "recorder-more": "8:00 AM", "recorder-empty": "Recorder", "recorder-live": "Recording", "recorder-paused": "Paused",
    "recorder-player": "5:30 PM", "recorder-named": "Team meeting", "recorder-named-player": "Team meeting", "recorder-long": "Dec 26, 9:12 AM", "recorder-long-player": "Dec 26, 9:12 AM", "recorder-long-delete": "Delete this recording?", "recorder-delete": "Delete this recording?", "recorder-no-card": "Try Again", "recorder-reading": "Reading your card...",
}
SPECTRUM = {
    "spectrum": "10 s ago", "spectrum-marker": "Wi-Fi channel 11", "spectrum-paused": "Paused", "spectrum-oven": "10 s ago", "spectrum-density": "Often",
    "spectrum-ssids": "Zigbee", "spectrum-picked": "Channel 6", "spectrum-usage": "Zigbee", "spectrum-zigbee": "Use channel 25", "spectrum-listening": "Listening...",
    "spectrum-first": "Start", "spectrum-failed": "Try Again", "spectrum-note": "Try Again",
}
# Each harness (esp32/simulator/CMakeLists.txt) with its screens, and a text that each shows.
HARNESSES = {
    "amulet_settings": SETTINGS, "amulet_face": FACE, "amulet_apps": APPS, "amulet_time_apps": TIME_APPS, "amulet_music_app": MUSIC,
    "amulet_clawdmeter_app": CLAWDMETER, "amulet_sampler_app": SAMPLER, "amulet_level_app": LEVEL, "amulet_spectrum_app": SPECTRUM,
    "amulet_recovery": {"recovery": "Start Normally", "recovery-failed": "Switch to Stable", "recovery-failed-stable": "Start Normally",
                        "recovery-more": "Power Off", "recovery-info": "Device Info", "recovery-erase": "Hold to Erase (3 s)"},
    "amulet_recorder_app": RECORDER,
}
HARNESS = {scene: harness for harness, scenes in HARNESSES.items() for scene in scenes}


def check(scene, update):
    from PIL import Image

    with tempfile.TemporaryDirectory() as tmp:
        frame = Path(tmp) / "frame.ppm"
        harness = HARNESS[scene]
        command = [BUILD / harness, *(["480", "480", "0", "2.16"] if harness == "amulet_settings" else []), scene, frame]
        with subprocess.Popen(command,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
            def send(line):
                print(line, file=proc.stdin, flush=True)

            def expect(pattern, _timeout):   # deadline ends the harness, and with it the lines
                for line in proc.stdout:
                    if match := re.search(pattern, line):
                        return match
                raise AssertionError(f"{scene} stopped before returning its layout")

            charm = Charm(send, expect)
            deadline = Timer(SCENE_S, proc.kill)
            deadline.start()
            try:
                items = charm.ui(text=HARNESSES[harness][scene]).find()
                assert charm.size == (480, 480) and len(items) == 1, (scene, items)
                proc.stdin.close()
                proc.wait()
            finally:
                deadline.cancel()
                proc.kill()
        assert proc.returncode == 0, scene
        actual = Image.open(frame).convert("RGB")
        golden = GOLDENS / f"{scene}.png"
        if update:
            GOLDENS.mkdir(exist_ok=True)
            actual.save(golden)
        elif actual != Image.open(golden).convert("RGB"):
            out = BUILD / golden.name
            actual.save(out)
            raise AssertionError(f"{scene} changed. Inspect {out} against {golden}")


def check_all(scenes, update):
    """Side by side, and all of them whatever fails. Returns how many did."""
    failed = 0
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for scene, result in [(scene, pool.submit(check, scene, update)) for scene in scenes]:
            if error := result.exception():
                failed += 1
                print(f"FAILED {scene}: {error or type(error).__name__}")
            else:
                print(f"OK {scene}")
    return failed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--update-goldens", action="store_true")
    parser.add_argument("--release", action="store_true", help="compare every screen")
    parser.add_argument("screens", nargs="*", help=", ".join(HARNESS))
    options = parser.parse_args()
    if options.release and (options.screens or options.update_goldens):
        parser.error("--release compares every screen and cannot update goldens")
    if not options.release and not options.screens:
        parser.error("name the screens, or --release for every one")
    for scene in options.screens:
        if scene not in HARNESS:
            parser.error(f"Unknown screen {scene}. Choose from {', '.join(HARNESS)}")
    if failed := check_all(HARNESS if options.release else options.screens, options.update_goldens):
        raise SystemExit(f"{failed} screens failed")
