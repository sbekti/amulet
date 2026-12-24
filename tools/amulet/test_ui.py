"""Compare deterministic Settings, App Store and app frames and query the labels that make each screen usable."""
import argparse
import re
from pathlib import Path
import subprocess
import tempfile

from bench.charm import Charm

TOOLS = Path(__file__).resolve().parent
BUILD = TOOLS.parents[1] / "esp32/simulator/build"
GOLDENS = TOOLS / "hil/goldens"
SCENES = {
    "settings": "Settings", "wifi": "Other Network", "wifi-trust": "CA Fingerprint", "display": "Brightness",
    "developer": "Server Address", "developer-pairing": "012 345", "history": "256 KB", "computer-address": "Computer Address",
    "reset": "Cancel", "available": "Download & Install",
    "download": "Downloading 42%", "verify": "Verifying update...", "current": "Up to date",
    "failed": "Try Again", "activity": "31%", "activity-more": "Pomodoro, 108 KB",
    "activity-start": "CPU 1",
    "battery": "Up to 200 mA", "battery-hot": "Charging slowly to stay cool",
    "battery-full": "Fully charged", "battery-low": "18%  3.61 V",
    "battery-saver": "Battery Saver", "alert": "Turn Off Saver", "crash": "OK", "plugged": "42", "plugged-full": "Fully charged", "quick": "Quick Settings", "quick-usb": "Quick Settings",
    "charging": "Maximum Current",
    "tailnet": "Off", "tailnet-connecting": "Connecting", "tailnet-connected": "100.64.18.34",
    "tailnet-sign-in": "Sign In", "tailnet-refused": "Not approved", "tailnet-failed": "Couldn't connect",
    "tailnet-crowded": "Tailscale",
    "home-countdown": "12:34", "home-stopwatch": "1:02:03", "home-over": "Focus done",
    "home-music": "Morning Light", "home-music-long": "A Song With a Very Long Title", "home-music-timer": "12:34",
}
APPS_SCENES = {
    "apps": "App Store", "apps-many": "Notes", "apps-options": "Move", "apps-move": "Move Sampler", "store": "Update available", "store-offline": "Wi-Fi Settings",
    "store-unreachable": "Try Again", "store-install": "Install",
    "store-installing": "Installing...", "store-failed": "Try Again", "store-update": "Update",
    "store-long": "Install", "store-newer": "Update Charm", "store-remove": "Remove App?",
}
TIME_SCENES = {
    "pomodoro": "Focus", "pomodoro-dim": "min", "timer": "Custom", "timer-custom": "sec", "timer-running": "Timer",
    "timer-paused": "Paused", "timer-over": "Time's up", "timer-dim": "min", "stopwatch": "Start",
    "stopwatch-laps": "Reset", "stopwatch-hours": "Reset", "calculator": "1,234.5",
    "calculator-long": "-123,456,789,012", "calculator-tip": "Tip on 48.50", "calculator-tips": "Each",
    "calculator-tips-most": "9,600.00",
}
MUSIC_SCENES = {
    "music": "Cafe del Mar", "music-current": "\ue037", "music-many": "First 100 of 130", "music-reading": "Reading your card...",
    "music-no-card": "Try Again", "music-empty": "Try Again", "music-player": "1 of 6", "music-paused": "\ue037",
    "music-long": "3 of 6", "music-folders": "02 - Middle", "music-elsewhere": "Second Album",
    "music-shuffled": "Another Song", "music-cover": "Another Song", "music-bars": "The Example Orchestra", "music-cover-white": "Another Song",
}
CLAWDMETER_SCENES = {
    "clawdmeter": "25%", "clawdmeter-codex": "Used up", "clawdmeter-new": "Not started yet",
    "clawdmeter-week": "12%", "clawdmeter-old": "Updated 25m ago", "clawdmeter-dim": "40%",
    "clawdmeter-waits": "Needs you", "clawdmeter-connect": "Enter Address", "clawdmeter-unreachable": "Try Again",
}
SAMPLER_SCENES = {"sampler": "DJ Horn", "sampler-playing": "Startup", "sampler-muted": "Muted", "sampler-end": "Whistle"}
SPECTRUM_SCENES = {
    "spectrum": "10 s ago", "spectrum-marker": "Wi-Fi channel 11", "spectrum-paused": "Paused", "spectrum-oven": "10 s ago", "spectrum-density": "Often",
    "spectrum-ssids": "Zigbee", "spectrum-picked": "Channel 6", "spectrum-usage": "Zigbee", "spectrum-zigbee": "Use channel 25", "spectrum-listening": "Listening...",
    "spectrum-first": "Start", "spectrum-failed": "Try Again", "spectrum-note": "Try Again",
}
SCENES |= APPS_SCENES | TIME_SCENES | MUSIC_SCENES | CLAWDMETER_SCENES | SAMPLER_SCENES | SPECTRUM_SCENES


def check(scene, text, update):
    from PIL import Image

    with tempfile.TemporaryDirectory() as tmp:
        frame = Path(tmp) / "frame.ppm"
        command = ([BUILD / "amulet_apps", scene, frame] if scene in APPS_SCENES else
                   [BUILD / "amulet_time_apps", scene, frame] if scene in TIME_SCENES else
                   [BUILD / "amulet_music_app", scene, frame] if scene in MUSIC_SCENES else
                   [BUILD / "amulet_clawdmeter_app", scene, frame] if scene in CLAWDMETER_SCENES else
                   [BUILD / "amulet_sampler_app", scene, frame] if scene in SAMPLER_SCENES else
                   [BUILD / "amulet_spectrum_app", scene, frame] if scene in SPECTRUM_SCENES else
                   [BUILD / "amulet_settings", "480", "480", "0", "2.16", scene, frame])
        with subprocess.Popen(command,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
            def send(line):
                print(line, file=proc.stdin, flush=True)

            def expect(pattern, timeout):
                for line in proc.stdout:
                    if match := re.search(pattern, line):
                        return match
                raise AssertionError(f"{scene} stopped before returning its layout")

            charm = Charm(send, expect)
            try:
                items = charm.ui(text=text).find()
                assert charm.size == (480, 480) and len(items) == 1, (scene, items)
                if scene == "wifi":
                    assert items[0]["h"] <= 36, "Other Network wrapped"
            finally:
                proc.stdin.close()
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
        print(f"OK {scene}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--update-goldens", action="store_true")
    parser.add_argument("--release", action="store_true", help="compare every screen")
    parser.add_argument("screens", nargs="*", help=", ".join(SCENES))
    options = parser.parse_args()
    if options.release and (options.screens or options.update_goldens):
        parser.error("--release compares every screen and cannot update goldens")
    if not options.release and not options.screens:
        parser.print_help()
        parser.exit(2 if options.update_goldens else 0)
    for scene in options.screens:
        if scene not in SCENES:
            parser.error(f"Unknown screen {scene}. Choose from {', '.join(SCENES)}")
    for scene in SCENES if options.release else options.screens:
        check(scene, SCENES[scene], options.update_goldens)
