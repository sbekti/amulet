from datetime import datetime, timezone
import json
import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import urlopen

import usage
from usage import SESSION, WEEK


def at(*when):
    return int(datetime(*when, tzinfo=timezone.utc).timestamp())


NOW = at(2026, 12, 22, 20, 14)
CLAUDE = """You are currently using your subscription to power your Claude Code usage

Current session: 37% used · 1h 4m of 5h · resets Dec 23, 12:10am (UTC)
Current week (all models): 42% used · day 2 of 7 · resets Dec 28, 2pm (UTC)
Current week (Fable): 80% used · resets Dec 28, 2pm (UTC)
"""


def codex(primary, secondary=None):
    def window(minutes, used, reset):
        return {"windowDurationMins": minutes, "usedPercent": used, "resetsAt": reset}
    return {"rateLimits": {"primary": window(*primary), "secondary": window(*secondary) if secondary else None}}


class Claude(unittest.TestCase):
    def windows(self, text, now=NOW):
        return usage.claude_windows(text, now)

    def test_reads_both_windows_and_no_single_models(self):
        self.assertEqual(self.windows(CLAUDE), {SESSION: (37, at(2026, 12, 23, 0, 10)),
                                                WEEK: (42, at(2026, 12, 28, 14))})

    def test_wording_before_december_2026(self):
        text = "Current session: 99.6% used · resets Dec 23, 7am (UTC)\n"
        self.assertEqual(self.windows(text)[SESSION], (99, at(2026, 12, 23, 7)))

    def test_a_week_that_ends_next_year(self):
        for date in ("Jan 2", "Jan 2, 2027"):
            text = f"Current week (all models): 100% used · resets {date}, 9:59pm (UTC)\n"
            self.assertEqual(self.windows(text, at(2026, 12, 27))[WEEK], (100, at(2027, 1, 2, 21, 59)))

    def test_a_session_that_has_not_started(self):
        week = CLAUDE.splitlines()[3]
        for text in (week, f"Current session: 0% used\n{week}"):
            self.assertEqual(self.windows(text)[SESSION], (0, 0))

    def test_signed_out_or_without_a_subscription(self):
        for text in ("Invalid API key · Please run /login", "Estimated cost:        $0.0000\nTotal duration:  0s"):
            with self.assertRaises(usage.SignedOut):
                self.windows(text)

    def test_unknown_wording_is_no_reading(self):
        for text in ("", "Try again later", "Current session: 37% used · resets tomorrow"):
            with self.assertRaises(ValueError):
                self.windows(text)


class Codex(unittest.TestCase):
    def test_reads_the_plan_and_not_a_model(self):
        reply = codex((SESSION, 10, NOW + 60), (WEEK, 63.9, NOW + 90))
        self.assertEqual(usage.codex_windows(reply, NOW), {SESSION: (10, NOW + 60), WEEK: (63, NOW + 90)})
        reply["rateLimitsByLimitId"] = {"codex": codex((SESSION, 70, NOW + 60))["rateLimits"]}
        self.assertEqual(usage.codex_windows(reply, NOW), {SESSION: (70, NOW + 60)})

    def test_a_weekly_plan_has_its_week_first(self):
        self.assertEqual(usage.codex_windows(codex((WEEK, 5, NOW + 90)), NOW), {WEEK: (5, NOW + 90)})

    def test_an_unused_window_has_not_started(self):
        self.assertEqual(usage.codex_windows(codex((SESSION, 0, NOW + SESSION * 60)), NOW), {SESSION: (0, 0)})


def coming_from(address):
    """A handler's setup, as if the connection came from address."""
    setup = usage.Handler.setup

    def pretend(handler):
        handler.client_address = address, 1
        setup(handler)
    return pretend


class Service(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.logs = Path(folder.name)
        self.replies = []
        self.provider = usage.Provider("Test", self.reply, self.logs)

    def reply(self):
        reply = self.replies.pop(0)
        if isinstance(reply, Exception):
            raise reply
        return reply

    def poll(self, reply):
        self.replies.append(reply)
        self.provider.poll()

    def test_a_failure_keeps_the_last_reading_and_waits_longer_each_time(self):
        self.poll({WEEK: (5, NOW)})
        kept = self.provider.line(NOW)
        waits = []
        with self.assertLogs(level="WARNING"):
            for _ in range(8):
                self.poll(ValueError("new wording"))
                waits.append(round(self.provider.next - time.time()))
        self.assertEqual(self.provider.line(NOW), kept)
        self.assertEqual(waits, [60, 120, 240, 480, 960, 1800, 1800, 1800])

    def test_signing_out_drops_the_reading(self):
        self.poll({WEEK: (5, NOW)})
        self.poll(usage.SignedOut())
        self.assertRegex(self.provider.line(NOW), rf"^{usage.SIGNED_OUT} \d+ 0 -1 0 -1 0$")

    def test_reads_again_after_five_minutes_or_at_a_reset(self):
        now = time.time()
        self.assertTrue(self.provider.due(now))
        self.poll({SESSION: (5, int(now) + 100)})
        self.assertFalse(self.provider.due(now + 99))
        self.assertTrue(self.provider.due(now + 101))
        self.assertTrue(self.provider.due(now + usage.POLL_S + 1))

    def test_working_while_a_session_writes_its_log(self):
        self.assertFalse(self.provider.working(NOW))
        log = self.logs / "2026/12/session.jsonl"
        log.parent.mkdir(parents=True)
        log.touch()
        os.utime(log, (NOW, NOW))
        self.assertTrue(self.provider.working(NOW + usage.WORKING_S - 1))
        self.assertFalse(self.provider.working(NOW + usage.WORKING_S + 1))

    def test_a_session_waits_until_its_log_goes_on(self):
        log = self.logs / "session.jsonl"

        def write(when):
            log.touch()
            os.utime(log, (when, when))
        write(NOW)
        self.provider.hook({"hook_event_name": "Notification", "transcript_path": str(log)}, NOW)
        write(NOW + 1)   # the question itself
        self.assertEqual(self.provider.line(NOW + 2).split()[2], "2")
        write(NOW + 30)
        self.assertEqual(self.provider.line(NOW + 31).split()[2], "1")

        self.provider.hook({"hook_event_name": "Stop", "transcript_path": str(log)}, NOW + 40)
        self.assertFalse(self.provider.waiting(NOW + 41))
        self.assertTrue(self.provider.waiting(NOW + 101))
        self.assertFalse(self.provider.waiting(NOW + 101 + usage.WAITING_MAX_S))
        self.assertEqual(self.provider.waits, {})
        for other in (None, "/another/account/session.jsonl"):
            self.provider.hook({"hook_event_name": "PreToolUse", "transcript_path": other}, NOW)
            self.assertEqual(self.provider.waits, {})

    def serve(self):
        server = usage.Server(("127.0.0.1", 0), [self.provider])
        self.addCleanup(server.server_close)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.shutdown)
        return f"http://127.0.0.1:{server.server_port}/"

    def test_hooks_reach_the_service(self):
        url = self.serve()

        def post(path, body):
            try:
                with urlopen(url + path, body) as reply:
                    return reply.status
            except HTTPError as error:
                error.close()
                return error.code
        event = json.dumps({"hook_event_name": "PermissionRequest", "transcript_path": f"{self.logs}/none"}).encode()
        self.assertEqual(post("test", event), 204)
        self.assertTrue(self.provider.waiting(time.time()))
        self.assertEqual([post("other", event), post("test", b"{"), post("test", b"[]"), post("test", b"")],
                         [404, 400, 400, 404])

    def test_the_charm_gets_numbers_once_it_has_asked(self):
        self.replies.append({SESSION: (37, NOW), WEEK: (42, NOW + 1)})
        url = self.serve()

        def ask():
            with urlopen(url + "usage") as reply:
                return reply.read().decode().splitlines()

        head, first = ask()
        self.assertRegex(head, r"^1 \d+ -?\d+$")
        self.assertEqual(first, f"{usage.UNREAD} 0 0 -1 0 -1 0")
        deadline = time.time() + 5
        while (line := ask()[1]) == first and time.time() < deadline:
            time.sleep(0.01)
        self.assertRegex(line, rf"^{usage.OK} \d+ 0 37 {NOW} 42 {NOW + 1}$")
        self.assertEqual(self.replies, [])
        self.assertEqual(self.refusal(url), 404)

    def refusal(self, url):
        with self.assertRaises(HTTPError) as refused:
            urlopen(url)
        refused.exception.close()
        return refused.exception.code

    def test_only_private_addresses_get_an_answer(self):
        self.replies.append({WEEK: (42, NOW)})
        url = self.serve()
        for client, refused in (("8.8.8.8", True), ("10.20.100.134", False), ("100.107.5.69", False)):
            with self.subTest(client=client), \
                    patch.object(usage.Handler, "setup", coming_from(client)):
                if refused:
                    self.assertEqual(self.refusal(url + "usage"), 403)
                else:
                    urlopen(url + "usage").close()
                    self.assertEqual(self.refusal(url + "status"), 404)
                    with self.assertRaises(HTTPError) as hook:
                        urlopen(url + "test", b"{}")
                    hook.exception.close()
                    self.assertEqual(hook.exception.code, 404)

    def test_status_says_who_asked_without_asking(self):
        self.replies.append({WEEK: (42, NOW)})
        url = self.serve()

        def status():
            with urlopen(url + "status") as reply:
                return reply.read().decode()
        self.assertTrue(status().startswith("Nobody has asked"))
        self.assertTrue(status().startswith("Nobody has asked"))
        urlopen(url + "usage").close()
        self.assertTrue(status().startswith("Last asked from this computer or through Tailscale, 0 min ago."))


class Install(unittest.TestCase):
    def test_the_service_finds_both_tools(self):
        with tempfile.TemporaryDirectory() as folder, \
                patch.multiple(usage, COPY=Path(folder, "copy/usage.py"), UNIT=Path(folder, "unit/it.service")), \
                patch.object(usage, "systemctl"), patch("builtins.print"), patch.object(usage, "answer"), \
                patch.object(usage.shutil, "which", lambda tool: f"/opt/{tool}/bin/{tool}"):
            usage.install("127.0.0.1")
            unit = usage.UNIT.read_text()
            self.assertEqual(usage.COPY.read_text(), Path(usage.__file__).read_text())
            self.assertIn("PATH=/opt/claude/bin:/opt/codex/bin:", unit)
            self.assertIn(f'"{usage.COPY}" serve 127.0.0.1\n', unit)
            usage.uninstall()
            self.assertFalse(usage.UNIT.exists() or usage.COPY.exists())

    def test_everywhere_the_hooks_stay_on_this_computer(self):
        with tempfile.TemporaryDirectory() as folder, patch.object(usage, "UNIT", Path(folder, "it.service")), \
                patch("builtins.print") as said:
            usage.UNIT.write_text('ExecStart=python3 "usage.py" serve 0.0.0.0\n')
            usage.hooks()
        text = "".join(str(call.args[0]) for call in said.call_args_list)
        self.assertIn("http://127.0.0.1:4557/claude", text)
        self.assertNotIn("0.0.0.0", text)

    def test_tailscale_without_an_interface_is_reached_on_loopback(self):
        with patch.object(usage.shutil, "which"), patch.object(usage.subprocess, "run") as run:
            run.return_value.stdout = "192.0.2.1\nfd7a::1\n"
            self.assertEqual(usage.listening("192.0.2.1"), "127.0.0.1")
            with self.assertRaises(SystemExit):
                usage.listening("192.0.2.2")


if __name__ == "__main__":
    unittest.main()
