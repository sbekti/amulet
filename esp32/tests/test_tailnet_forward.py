"""The charm forwards nothing into Tailscale's network (main/lwip_hooks/tailnet_forward_guard.h), on ESP-IDF's own lwIP."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

from host_sanitizers import sanitizer_flags
from test_lwip_tcp_options import LWIP_CORE, ROOT, TESTS, lwip_source, shipped_tcp


class TailnetForwardTest(unittest.TestCase):
    def test_nothing_is_forwarded_to_tailscale(self):
        lwip = lwip_source()
        if not lwip:
            self.skipTest("set IDF_PATH or LWIP_SOURCE_DIR for the lwIP host tests")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "forward"
            subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(),
                            "-DCONFIG_MUSE_CHARM_TAILNET=1", "-DIP_FORWARD=1", "-DLWIP_HOOK_IP4_ROUTE_SRC=route_by_source",
                            "-include", TESTS / "tailnet_forward_route.h",
                            *(f"-DGADGET_TCP_{name}={value}" for name, value in shipped_tcp().items()),
                            "-I", TESTS / "lwip_host", "-I", ROOT / "main/lwip_hooks", "-I", lwip / "src/include",
                            TESTS / "tailnet_forward_harness.c", *(lwip / "src" / name for name in LWIP_CORE),
                            "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
