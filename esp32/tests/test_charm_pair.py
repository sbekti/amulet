"""The charm's PIN pairing, with ESP-IDF's own SRP code, against the computer's (tools/amulet/bench/wireless.py)."""
import asyncio
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

TESTS = Path(__file__).resolve().parent
sys.path[:0] = [str(TESTS), str(TESTS.parents[1] / "tools/amulet/bench")]
from host_crypto import cc_command, cxx_command, psa_crypto_flags, split_flags  # noqa: E402
from host_sanitizers import sanitizer_flags  # noqa: E402
import srp  # noqa: E402
import wireless  # noqa: E402

STUBS = {
    "esp_log.h": "#include <stdio.h>\n#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGD ESP_LOGE\n"
                 "#define ESP_LOG_BUFFER_HEX_LEVEL(...) ((void)0)\n",
    "esp_err.h": "typedef int esp_err_t;\nenum { ESP_OK, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG,\n"
                 "       ESP_ERR_INVALID_STATE };\n",
    "esp_check.h": "#define ESP_RETURN_ON_FALSE(ok, value, ...) do { if (!(ok)) return value; } while (0)\n"
                   "#define ESP_GOTO_ON_FALSE(ok, value, label, ...) \\\n"
                   "    do { if (!(ok)) { ret = value; goto label; } } while (0)\n",
    # A salt that starts with a zero byte trips a bug in ESP-IDF 6.0.3, which wireless.pair() works around.
    "esp_random.h": "#include <sys/random.h>\nstatic inline void esp_fill_random(void *out, size_t len)\n"
                    "{\n    do getrandom(out, len, 0); while (!*(char *)out);\n}\n",
    "lwip/sockets.h": "#include <sys/socket.h>\n",
}


class PairTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        idf = os.environ.get("IDF_PATH")
        if not idf:
            raise unittest.SkipTest("Set IDF_PATH for ESP-IDF's SRP code")
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        root = Path(tmp.name)
        for name, text in STUBS.items():
            (root / name).parent.mkdir(exist_ok=True)
            (root / name).write_text("#pragma once\n" + text)
        protocomm = Path(idf) / "components/protocomm"
        flags, libraries = split_flags(psa_crypto_flags(cxx_command(), root))
        cls.binary = root / "charm_pair"
        subprocess.run([*cc_command(), "-std=gnu11", "-Wall", "-Wno-unused", *sanitizer_flags(),
                        "-I", root, "-I", TESTS.parent / "main",
                        "-I", protocomm / "include/crypto/srp6a", "-I", protocomm / "src/crypto/srp6a", *flags,
                        "-include", root / "esp_random.h", TESTS / "charm_pair_harness.c",
                        protocomm / "src/crypto/srp6a/esp_srp.c", protocomm / "src/crypto/srp6a/esp_srp_mpi.c",
                        *libraries, "-o", cls.binary], check=True)

    def charm(self, server, pin):
        """Answers one connection as the charm does. Returns the key in hex, "refused" or "lost"."""
        connection, _ = server.accept()
        with connection:
            return subprocess.run([self.binary, pin, str(connection.fileno())], pass_fds=[connection.fileno()],
                                  stdout=subprocess.PIPE, text=True, check=True, timeout=30).stdout.strip()

    def agree(self, shown, typed):
        """What the charm and the computer each end up with."""
        with socket.create_server(("127.0.0.1", 0)) as server, ThreadPoolExecutor(1) as pool, \
                patch.object(wireless, "PORT", server.getsockname()[1]):
            computer = pool.submit(asyncio.run, wireless.agree("127.0.0.1", typed))
            return self.charm(server, shown), computer.result()

    def test_the_right_pin_gives_both_the_same_new_key(self):
        keys = set()
        for pin in ("000000", "012345", "999999"):
            charm, computer = self.agree(pin, pin)
            self.assertEqual(charm, computer.hex())
            keys.add(charm)
        self.assertEqual(len(keys), 3)

    def test_a_wrong_pin_is_refused(self):
        for typed in ("123457", "12345", ""):
            with self.subTest(typed):
                self.assertEqual(self.agree("123456", typed), ("refused", None))

    def test_a_computer_that_leaves_is_not_a_wrong_pin(self):
        for sent in (b"", bytes(383), b"\2" * 384):
            with self.subTest(len(sent)), socket.create_server(("127.0.0.1", 0)) as server:
                with socket.create_connection(server.getsockname()) as computer:
                    computer.sendall(sent)
                    computer.shutdown(socket.SHUT_WR)
                    self.assertEqual(self.charm(server, "123456"), "lost")

    def test_a_public_key_that_would_give_away_the_result_is_dropped(self):
        for key in (0, srp.N):   # RFC 5054, 2.5.4
            with self.subTest(key), socket.create_server(("127.0.0.1", 0)) as server:
                with socket.create_connection(server.getsockname()) as computer:
                    computer.sendall(srp.padded(key) + bytes(64))
                    self.assertEqual(self.charm(server, "123456"), "lost")


if __name__ == "__main__":
    unittest.main()
