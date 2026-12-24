import hashlib
import http.client
import json
import os
from pathlib import Path
import shutil
import re
import subprocess
import tempfile
import threading
import unittest
from unittest.mock import Mock, patch
from http.server import ThreadingHTTPServer

from firmware import ASSET, ESP, check_tag, check_tailnet, sizes, validate, version
from serve import FirmwareHandler, custom_server, install


class FirmwareTest(unittest.TestCase):
    def test_protected_slot_blocks_installs_before_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["git", "init", "-q", tmp], check=True)
            cli = Path(tmp) / "tools/amulet/amulet"
            cli.parent.mkdir(parents=True)
            shutil.copy(Path(__file__).with_name("amulet"), cli)
            subprocess.run([cli, "protect", "ota_1"], check=True, capture_output=True)
            for args in (["flash"], ["ota"], ["--wifi", "ota"]):
                result = subprocess.run([cli, *args], capture_output=True, text=True)
                self.assertEqual(result.returncode, 1)
                self.assertIn("preserve ota_1", result.stderr)
            self.assertIn("unlocked", subprocess.check_output([cli, "protect", "off"], text=True))

    def test_failed_build_never_installs_the_previous_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            subprocess.run(["git", "init", "-q", tmp], check=True)
            cli = tmp / "tools/amulet/amulet"
            cli.parent.mkdir(parents=True)
            shutil.copy(Path(__file__).with_name("amulet"), cli)
            (tmp / "key.pem").touch()
            (cli.parent / "serve.py").write_text("print('installing')")
            # Only the compile fails. Signing the image left from the last build would work.
            (tmp / "docker").write_text("#!/bin/sh\ncase \"$*\" in *firmware.py*) exit 1 ;; esac\n")
            (tmp / "docker").chmod(0o755)
            env = os.environ | dict(HOME=str(tmp), PATH=f"{tmp}:{os.environ['PATH']}",
                                    AMULET_SIGNING_KEY_FILE=str(tmp / "key.pem"))
            for args in (["ota"], ["--wifi", "ota"]):
                result = subprocess.run([cli, *args], capture_output=True, text=True, env=env)
                self.assertNotEqual(result.returncode, 0, args)
                self.assertNotIn("installing", result.stdout, args)

    def test_sizes_use_the_matching_image_and_reserve_its_signature(self):
        with tempfile.TemporaryDirectory() as tmp, patch("firmware.TARGET", Path(tmp)):
            target = Path(tmp)
            elf = target / "muse-gadget.elf"
            elf.write_bytes(b"probe")
            image = bytearray(65536)
            image[176:208] = hashlib.sha256(elf.read_bytes()).digest()
            (target / "muse-gadget.bin").write_bytes(image)
            sections = ".ext_ram.dummy 131040 0\n" + "".join(
                f".{s} 16 0\n" for s in ("flash.text", "flash.rodata", "iram0.text", "iram0.vectors",
                                        "dram0.data", "dram0.bss", "ext_ram.bss"))
            with patch("firmware.subprocess.check_output", return_value=sections):
                report = sizes()
            self.assertEqual(report["xip_reserved_bytes"], 131072)
            self.assertEqual(report["signed_bytes"], len(image) + 4096)
            self.assertEqual(report["slot_free_bytes"], 4194304 - len(image) - 4096)
            elf.write_bytes(b"new build")
            with self.assertRaises(SystemExit):
                sizes()

    def test_tailnet_rejects_debug_logging_and_insecure_configuration(self):
        required = {"CONFIG_ML_CTRL_TLS=y", "CONFIG_ML_CTRL_TLS_VERIFY_CERT=y",
                    "CONFIG_ML_PACKET_FILTER_ENFORCE=y", "CONFIG_ML_DERP_VERIFY_CERT=y",
                    'CONFIG_ML_CTRL_HOST="controlplane.tailscale.com"', "CONFIG_LOG_MAXIMUM_LEVEL=3"}
        check_tailnet(required)
        for flag in required:
            with self.subTest(flag=flag), self.assertRaises(SystemExit):
                check_tailnet(required - {flag})
        with self.assertRaises(SystemExit):
            check_tailnet(required - {"CONFIG_LOG_MAXIMUM_LEVEL=3"} | {"CONFIG_LOG_MAXIMUM_LEVEL=4"})
        with self.assertRaises(SystemExit):
            check_tailnet(required | {"CONFIG_ML_SUBNET_ROUTER=y"})

    @patch("serve.time.sleep")
    def test_wireless_install_requires_confirmed_identity_after_lost_reply(self, sleep):
        image = bytes(range(256))
        sha = image[176:208].hex()
        current = dict(trial=False, sha="old", usb=False, battery_pct=40, uptime_us=10000)
        confirmed = dict(sha=sha, trial=False)
        query = Mock(side_effect=[current, dict(ok=True, busy=True), dict(ok=True, busy=False, available=True),
                                  TimeoutError(), ConnectionRefusedError(), confirmed | dict(trial=True), confirmed])
        self.assertEqual(install(image, query), confirmed)
        commands = [call.args[0] for call in query.call_args_list]
        self.assertEqual(commands, [">bench?", ">update.check", ">update?", ">update.install=" + sha,
                                    ">bench?", ">bench?", ">bench?"])

    @patch("serve.time.sleep")
    def test_wireless_update_stops_on_refusal_or_rollback(self, sleep):
        current = dict(trial=False, sha="old", usb=False, battery_pct=50, uptime_us=10000)
        offer = dict(ok=True, busy=False, available=True)
        for responses in ([current | dict(battery_pct=-1)], [current | dict(trial=True)],
                          [current, offer, dict(ok=False)],
                          [current, offer, dict(ok=True), current | dict(uptime_us=100)]):
            with self.assertRaises(RuntimeError):
                install(bytes(256), Mock(side_effect=responses))

    def test_the_update_server_is_switched_only_when_it_needs_to_be(self):
        class Link:
            def __init__(self, name):
                self.close = lambda: None

            def send(self, line):
                sent.append(line)
                if line.startswith(">ui.tap="):
                    state["checked"] = not state["checked"]
                item = dict(text="Custom Update Server", x=0, y=0, w=9, h=9, **state)
                self.answer = {">wake": "@wake", ">ui.idle=3000": '@ui.idle {"ms":1}', ">page=face": "mg.bench: page face",
                               ">page=settings/developer": "mg.bench: page settings/developer"}.get(
                    line, '@ui.tap {"ok":true}' if ".tap" in line else "@ui " + json.dumps(dict(w=480, h=480, items=[item])))

            def expect(self, pattern, timeout):
                return re.search(pattern, self.answer + "\n")

        for was in (False, True):
            for on in (False, True):
                state, sent = dict(checked=was), []
                with self.subTest(was=was, on=on), patch("serve.Link", Link):
                    self.assertEqual(custom_server(on), was)
                    self.assertEqual(state["checked"], on)
                    self.assertEqual(sum(".tap" in line for line in sent), was != on)
                    self.assertEqual([line for line in sent if ".idle" not in line][-1], ">page=face")

    def test_charm_upgrade_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "versions"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", ESP / "main",
                            "-x", "c", "-", "-o", binary], text=True, check=True, input=r"""
#include "charm_version.h"
#include <assert.h>
int main(void) {
    assert(charm_upgrade("1.9.0", "1.10.0", false));
    assert(!charm_upgrade("1.0.0", "1.0.0", false));
    assert(!charm_upgrade("2.0.0", "1.99.99", false));
    assert(charm_upgrade("2.0.0+g0123abcd.dirty", "1.0.0", false));
    assert(charm_upgrade("2.0.0", "1.0.0+g0123abcd", true));
    assert(!charm_upgrade("1.0.0", "2.0.0+g0123abcd", false));
    assert(!charm_upgrade("1.0.0", "2.0.0", true));
    assert(!charm_upgrade("1.0.0", "2.0.0+g0123abc", true));
    assert(!charm_upgrade("1.0.0", "2.0.0-rc1", false));
    assert(!charm_upgrade("1.0.0", "2.0.01", false));
    assert(!charm_upgrade("1.0.0", "4294967296.0.0", false));
}
""")
            subprocess.run([binary], check=True)

    def test_only_the_clean_tagged_commit_is_a_release(self):
        base = (ESP / "version.txt").read_text().strip()
        for status, tags, expected in [("", "v" + base, base), ("", "", base + "+g01234567"),
                                       ("", "v0.0.1", base + "+g01234567"),
                                       (" M file", "v" + base, base + "+g01234567.dirty")]:
            replies = {"status": status, "tag": tags, "rev-parse": "0123456789abcdef"}
            with self.subTest(status=status, tags=tags), patch("firmware.git", lambda *args: replies[args[0]]):
                self.assertEqual(version(), expected)

    def test_release_tag(self):
        check_tag("v1.10.0", "1.10.0", ["v1.9.9", "other"])
        for tag, releases in [("v1.10.0-beta", []), ("v1.9.9", []),
                              ("v1.10.0", ["v1.10.0"]), ("v1.10.0", ["v2.0.0"])]:
            with self.assertRaises(SystemExit):
                check_tag(tag, "1.10.0", releases)

    def test_publish_checks(self):
        image = bytearray(4096)
        image[0], image[12] = 0xe9, 9
        image[48:53] = b"1.2.3"
        image[288:294] = b"MGBD\1\x0f"
        image[312:328] = b"waveshare_s3_216"
        image[344:352] = hashlib.sha256(b"muse-gadget-waveshare-s3-216").digest()[:8]
        validate(image, "1.2.3")
        for offset in (0, 12, 48, 288, 293, 312, 344):
            wrong = image.copy()
            wrong[offset] ^= 1
            with self.assertRaises(SystemExit):
                validate(wrong, "1.2.3")
        with self.assertRaises(SystemExit):
            validate(image + b"mgst_" + b"x" * 43, "1.2.3")
        with self.assertRaises(SystemExit):
            validate(image + bytes(4194304), "1.2.3")

    def test_serve_only_app(self):
        with ThreadingHTTPServer(("127.0.0.1", 0), FirmwareHandler) as server:
            server.files = {"/" + ASSET: b"firmware"}
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                for path, status in [("/" + ASSET, 200), ("/", 404), ("/../sdkconfig", 404)]:
                    client = http.client.HTTPConnection(*server.server_address, timeout=2)
                    client.request("GET", path)
                    response = client.getresponse()
                    self.assertEqual(response.status, status)
                    if status == 200:
                        self.assertEqual(response.read(), b"firmware")
                    client.close()
            finally:
                server.shutdown()
                thread.join()
