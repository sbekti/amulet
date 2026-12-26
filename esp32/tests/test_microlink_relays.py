"""Tailscale's relays, on MicroLink as the firmware has it (test_microlink_routes.py): which one a packet takes, and the
connections themselves against small relays on this computer. TLS is a stand-in there; the rest is what the charm runs."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from host_sanitizers import sanitizer_flags
from test_lwip_tcp_options import TESTS
from test_microlink_routes import microlink_source


class MicrolinkRelaysTest(unittest.TestCase):
    def build(self, tmp, *sources, flags=()):
        binary = Path(tmp) / "relays"
        subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", "-pthread", *flags, "-o", binary, *sources], check=True)
        return binary

    def test_which_relay(self):
        component = microlink_source(self)
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "sdkconfig.h").write_text("#define CONFIG_ML_MAX_PEERS 4\n")
            binary = self.build(tmp, TESTS / "microlink_relay_harness.c", component / "src/ml_relay.c",
                                flags=[*sanitizer_flags(), "-Werror", f"-I{tmp}", f"-I{component / 'include'}"])
            subprocess.run([binary], check=True, timeout=10)

    def test_how_far_they_are(self):
        component = microlink_source(self)
        with tempfile.TemporaryDirectory() as tmp:
            binary = self.build(tmp, TESTS / "microlink_stun_harness.c", component / "src/ml_stun.c",
                                flags=[*sanitizer_flags(), f"-I{TESTS / 'microlink_derp_fakes'}", f"-I{component / 'include'}"])
            subprocess.run([binary], check=True, timeout=10)

    def test_connections(self):
        component = microlink_source(self)
        for kinds in ("", "thread"):
            with self.subTest(sanitizer=kinds or "default"), tempfile.TemporaryDirectory() as tmp:
                flags = [*sanitizer_flags(kinds=kinds), f"-I{TESTS / 'microlink_derp_fakes'}", "-Wno-unused-parameter", f"-I{component / 'include'}",
                         f"-I{component / 'src'}"]
                # Its clock and its waits run 20 times as fast.
                fast = [Path(tmp, f"{name}.o") for name in ("ml_derp", "ml_stun")]
                for path in fast:
                    subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", "-Dselect=fast_select", *flags, "-c",
                                    component / "src" / f"{path.stem}.c", "-o", path], check=True)
                binary = self.build(tmp, TESTS / "microlink_derp_harness.c", component / "src/ml_relay.c", *fast, flags=flags)
                subprocess.run([binary], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
