"""Networks behind a Tailscale subnet router, on MicroLink as the firmware has it: the pinned source with
tools/amulet/microlink.patch. Needs that source (firmware.py downloads and checks it) and ESP-IDF's lwIP headers."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from urllib.error import URLError

from host_sanitizers import sanitizer_flags
from test_lwip_tcp_options import ROOT, TESTS, lwip_source

sys.path.insert(0, str(ROOT.parent / "tools/amulet"))
from firmware import TARGET, microlink  # noqa: E402


class MicrolinkRoutesTest(unittest.TestCase):
    def test_a_network_behind_a_peer(self):
        lwip = lwip_source()
        if not lwip:
            self.skipTest("set IDF_PATH or LWIP_SOURCE_DIR for the lwIP host tests")
        try:
            component = microlink(TARGET)
        except URLError as error:
            self.skipTest(f"no MicroLink source: {error}")
        wireguard = component / "components/wireguard_lwip/src"
        host = component.parents[1] / component.parent.name.rsplit("-", 1)[0] / "test/host"   # beside the patched copy
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "routes"
            subprocess.run([os.environ.get("CC", "cc"), "-g", "-w", *sanitizer_flags(),
                            "-DLOCK_TCPIP_CORE()=", "-DUNLOCK_TCPIP_CORE()=",   # one thread here
                            *(f"-I{path}" for path in (host, host / "include", wireguard, component / "include",
                                                       lwip / "src/include")),
                            TESTS / "microlink_routes_harness.c", component / "src/ml_routes.c",
                            *(wireguard / f"{name}.c" for name in ("wireguardif", "wireguard", "wireguard-filter", "crypto")),
                            *sorted((wireguard / "crypto/refc").glob("*.c")), "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
