"""Exercise the charm supervisor without a network, account or flash device."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS))
from host_sanitizers import sanitizer_flags  # noqa: E402


class TailnetTests(unittest.TestCase):
    def test_lifecycle(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            shutil.copy(TESTS.parent / "main/charm_tailnet.c", root)
            for name in ("esp_attr", "freertos/FreeRTOS", "freertos/task", "lwip/opt", "microlink",
                         "muse_bootguard", "muse_stack", "nvs", "wifi_mgr"):
                header = root / (name + ".h")
                header.parent.mkdir(exist_ok=True)
                header.touch()
            binary = root / "tailnet"
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Werror",
                            *sanitizer_flags(), "-pthread", "-I", tmp, "-I", TESTS.parent / "components/muse", "-I", TESTS.parent / "main",
                            TESTS / "charm_tailnet_harness.c", "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=5)
