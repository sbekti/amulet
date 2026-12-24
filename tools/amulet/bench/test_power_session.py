"""amulet power start, status and stop, on this computer in place of the bench host, with a simulated PPK2: the real
owner, library, guard and chart read a pseudo-terminal that answers as the PPK2 does."""
import argparse
import contextlib
import os
import pty
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import tty
import unittest
import urllib.request
import zipfile
from pathlib import Path
from unittest.mock import patch

import power

WHEELS = sorted((Path.home() / ".cache/amulet").glob("p*-none-any.whl"))   # amulet test-tools gets them
ON_SYSTEMD = shutil.which("systemd-run") and not subprocess.run(
    ["systemctl", "--user", "show-environment"], capture_output=True).returncode
IDLE, SURGE = 1000 | 3 << 14, 5000 | 4 << 14   # a sample's ADC value and range: about 47 mA, and 5 A


class PPK2(threading.Thread):
    ARGUMENTS = {0x0c: 1, 0x0d: 2, 0x11: 1}

    def __init__(self):
        super().__init__(daemon=True)
        self.fd, theirs = pty.openpty()
        tty.setraw(theirs)
        os.set_blocking(self.fd, False)
        self.name_there = os.ttyname(theirs)
        self.theirs = theirs   # held, so that a program that closes it doesn't end the terminal
        self.sample = IDLE
        self.output = []       # each time it was turned on (1) or off (0)
        self.streaming = False
        self.gone = False

    def run(self):
        commands, due, waiting = b"", time.monotonic(), b""
        while not self.gone:
            with contextlib.suppress(BlockingIOError):
                commands += os.read(self.fd, 4096)
            while commands and len(commands) > (more := self.ARGUMENTS.get(commands[0], 0)):
                word, arguments, commands = commands[0], commands[1:1 + more], commands[1 + more:]
                if word == 0x19:
                    os.write(self.fd, b"Calibrated: 1\nHW: 9173\nIA: 0\nEND\n")
                elif word == 0x0c:
                    self.output.append(arguments[0])
                elif word in (0x06, 0x07):
                    self.streaming, due, waiting = word == 0x06, time.monotonic(), b""
            while self.streaming and time.monotonic() >= due:   # 100,000 samples a second
                waiting += struct.pack("<I", self.sample) * 200
                due += 0.002
            with contextlib.suppress(BlockingIOError):
                waiting = waiting[os.write(self.fd, waiting):] if waiting else waiting
            time.sleep(0.0005)


@unittest.skipUnless(ON_SYSTEMD and len(WHEELS) == 2, "needs a systemd user session and amulet test-tools")
class SessionTest(unittest.TestCase):
    def setUp(self):
        self.home = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.there = self.home / "there"
        self.ppk2 = PPK2()
        self.ppk2.start()
        self.addCleanup(setattr, self.ppk2, "gone", True)
        scripts = dict(ssh='for command; do :; done\nexec bash -c "$command"', loginctl=f'echo "$1" >> {self.home}/linger',
                       awake='trap "kill \\$!" TERM\n"$@" &\nwait; wait')   # as systemd-inhibit: the guard hears a stop twice
        for name, script in scripts.items():
            (self.home / name).write_text(f"#!/bin/sh\n{script}\n")
            (self.home / name).chmod(0o700)
        simulated = self.home / "simulated.whl"   # USB as the owner sees it
        with zipfile.ZipFile(simulated, "w") as wheel:
            wheel.writestr("sitecustomize.py", f"""
import types
from serial.tools import list_ports
list_ports.comports = lambda: [types.SimpleNamespace(device={self.ppk2.name_there!r}, product="PPK2", description="", vid=0x1915,
    pid=0xc00a, serial_number="amulet-test-{os.getpid()}", location=None, interface=None)]
""")
        self.unit = f"amulet-test-power-{os.getpid()}"
        self.enterContext(patch.multiple(power, UNIT=self.unit, THERE=str(self.there), RECORDINGS=self.home / "recordings",
                                          CONTROL=str(self.home / "control"), AWAKE=str(self.home / "awake")))
        self.enterContext(patch.dict(os.environ, PATH=f"{self.home}:{os.environ['PATH']}"))
        self.addCleanup(subprocess.run, ["systemctl", "--user", "kill", "--signal=SIGKILL", self.unit], capture_output=True)
        self.args = argparse.Namespace(host="bench", wheels=[*WHEELS, simulated], port=None, voltage_mv=3700, raw=False, seconds=10)

    def confirmed(self, action, *answers):
        with patch("sys.stdin") as terminal, patch("builtins.input", side_effect=answers):
            terminal.isatty.return_value = True
            return action(self.args)

    def wait_until(self, condition, what):
        end = time.monotonic() + 15
        while not condition():
            self.assertLess(time.monotonic(), end, what)
            time.sleep(0.1)

    def test_a_session_from_start_to_stop(self):
        started = self.confirmed(power.start, "yes", "yes", "yes")
        self.assertEqual(self.ppk2.output, [1])
        page = urllib.request.urlopen(power.CHART_URL, timeout=5).read()
        self.assertIn(started["recording"].encode(), page)
        with self.assertRaisesRegex(ValueError, "still there"):
            self.confirmed(power.start)
        label = "amulet-idle-0123456789abcdef"
        self.args.seconds = 1
        self.assertEqual(power.control(self.args, label)["active_label"], label)
        self.wait_until(lambda: power.control(self.args)["last_record"], "the timed run")
        power.check_owner(power.control(self.args))
        with self.assertRaisesRegex(ValueError, "Not confirmed"):
            self.confirmed(power.stop, "no")
        self.assertEqual(self.ppk2.output, [1])
        stopped = self.confirmed(power.stop, "yes")
        self.assertEqual(self.ppk2.output, [1, 0])
        self.assertIsNone(stopped["guard"])
        recording = Path(stopped["recording"])
        self.assertIn(label, (recording / "live.jsonl").read_text())
        self.assertIn('"finish"', (recording / "ppk.jsonl").read_text())
        self.assertFalse(self.there.exists())
        if not Path(f"/var/lib/systemd/linger/{os.environ['USER']}").exists():
            self.assertEqual((self.home / "linger").read_text().split(), ["enable-linger", "disable-linger"])

    def test_the_guard_cuts_too_much_current_and_the_recording_is_kept(self):
        self.confirmed(power.start, "yes", "yes", "yes")
        self.ppk2.sample = SURGE
        self.wait_until(lambda: self.ppk2.output == [1, 0], "the cut")
        self.wait_until(lambda: not power.running("bench"), "the end of the session")
        self.assertIn("too much current", power.stop(self.args)["guard"])
        self.assertFalse(self.there.exists())

    def test_the_guard_cuts_the_power_when_it_cannot_see(self):
        self.confirmed(power.start, "yes", "yes", "yes")
        self.ppk2.streaming = False
        self.wait_until(lambda: self.ppk2.output == [1, 0], "the cut")
        self.wait_until(lambda: not power.running("bench"), "the end of the session")
        self.assertIn("nothing measured", power.stop(self.args)["guard"])

    def test_stopping_the_service_cuts_the_power(self):
        self.confirmed(power.start, "yes", "yes", "yes")
        subprocess.run(["systemctl", "--user", "stop", self.unit], check=True, timeout=30)
        self.assertEqual(self.ppk2.output, [1, 0])
        self.assertIn("was stopped", power.stop(self.args)["guard"])

    def test_two_starts_at_once(self):
        first = []

        def answer(question):   # the other start gets ahead while this one asks
            if not first:
                first.append(None)
                first[0] = power.start(self.args)
            return "yes"

        with patch("sys.stdin") as terminal, patch("builtins.input", answer), self.assertRaisesRegex(ValueError, "exists"):
            terminal.isatty.return_value = True
            power.start(self.args)
        self.assertEqual(self.ppk2.output, [1])
        self.assertEqual(self.confirmed(power.stop, "yes")["recording"], str(power.RECORDINGS / first[0]["recording"]))

    def test_no_power_unless_the_bench_host_stays_awake(self):
        with patch.object(power, "AWAKE", "false"), self.assertRaisesRegex(ValueError, "didn't start"):
            self.confirmed(power.start, "yes", "yes", "yes")
        self.assertEqual(self.ppk2.output, [])

    def test_a_session_that_died_warns_that_the_output_may_be_on(self):
        self.confirmed(power.start, "yes", "yes", "yes")
        subprocess.run(["systemctl", "--user", "kill", "--signal=SIGKILL", self.unit], check=True)
        self.wait_until(lambda: not power.running("bench"), "the end of the session")
        with patch("sys.stderr") as said:
            power.stop(self.args)
        self.assertIn("without turning the output off", "".join(c.args[0] for c in said.write.call_args_list))
        self.assertEqual(self.ppk2.output, [1])

    def test_a_lost_connection_is_never_taken_for_the_end(self):
        self.confirmed(power.start, "yes", "yes", "yes")
        ssh = self.home / "ssh"
        works = ssh.read_text()
        ssh.write_text("#!/bin/sh\nexit 255\n")
        with self.assertRaisesRegex(ValueError, "255"):
            power.stop(self.args)
        ssh.write_text(works)
        self.assertTrue(power.running("bench"))
        self.assertTrue(self.there.exists())

    def test_no_power_without_a_person_or_a_guard(self):
        for terminal, answers in ((False, []), (True, ["yes", "no"])):
            with (self.subTest(answers), patch("sys.stdin") as stdin, patch("builtins.input", side_effect=answers),
                  self.assertRaisesRegex(ValueError, "Not confirmed")):
                stdin.isatty.return_value = terminal
                power.start(self.args)
        broken = self.home / "bench"
        broken.mkdir()
        for name in ("chart.py", "chart.html"):
            shutil.copy(power.BENCH / name, broken)
        (broken / "guard.py").write_text("raise SystemExit('broken')")
        with patch.object(power, "BENCH", broken), self.assertRaisesRegex(ValueError, "broken"):
            self.confirmed(power.start, "yes", "yes", "yes")
        self.assertEqual(self.ppk2.output, [])
        self.assertFalse(self.there.exists())


if __name__ == "__main__":
    unittest.main()
