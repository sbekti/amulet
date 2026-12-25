"""Tailscale and lwIP's routing (main/lwip_hooks/tailnet_route.h and tailnet_forward_guard.h), on ESP-IDF's own lwIP."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

from host_sanitizers import sanitizer_flags
from test_lwip_tcp_options import LWIP_CORE, ROOT, TESTS, lwip_source, shipped_tcp
from test_microlink_routes import tunnel_sources


class TailnetForwardTest(unittest.TestCase):
    def test_only_the_charms_own_packets_enter_the_tunnel(self):
        lwip = lwip_source()
        if not lwip:
            self.skipTest("set IDF_PATH or LWIP_SOURCE_DIR for the lwIP host tests")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "forward"
            subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(),
                            "-DCONFIG_MUSE_CHARM_TAILNET=1", "-DIP_FORWARD=1", "-DLWIP_UDP=1", "-DLWIP_DNS=1",
                            "-DLWIP_HOOK_IP4_ROUTE_SRC=ip4_route_src_hook",   # as in ESP-IDF's lwipopts.h
                            *(f"-DGADGET_TCP_{name}={value}" for name, value in shipped_tcp().items()),
                            "-I", TESTS / "lwip_host", "-I", ROOT / "main/lwip_hooks", "-I", lwip / "src/include",
                            *tunnel_sources(self), TESTS / "tailnet_forward_harness.c",
                            *(lwip / "src" / name for name in [*LWIP_CORE, "core/udp.c", "core/dns.c"]),
                            "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
