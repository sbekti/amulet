"""Split DNS over Tailscale (main/tailnet_dns.c), on ESP-IDF's own lwIP."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from host_cjson import HOST_CJSON, cjson_dir
from host_sanitizers import sanitizer_flags
from test_lwip_tcp_options import LWIP_CORE, ROOT, TESTS, lwip_source, shipped_tcp
from test_microlink_routes import tunnel_sources

FAKES = {
    "esp_attr.h": "#define EXT_RAM_BSS_ATTR\n",
    "esp_heap_caps.h": "#include <stdlib.h>\n#define heap_caps_calloc(n, size, caps) calloc(n, size)\n#define heap_caps_free free\n",
    "esp_log.h": "#define ESP_LOGI(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n",
    "secure_random.h": "#include <stdbool.h>\n#include <stddef.h>\nbool secure_random(void *out, size_t n);\n",
    # As ESP-IDF's lwip_default_hooks.h with CONFIG_LWIP_HOOK_DNS_EXT_RESOLVE_CUSTOM
    "dns_hook.h": "#include \"lwip/dns.h\"\nint lwip_hook_dns_external_resolve(const char *name, ip_addr_t *addr, "
                  "dns_found_callback found, void *arg, u8_t type, err_t *err);\nvoid core_lock(void);\nvoid core_unlock(void);\n",
    "esp_err.h": "typedef int esp_err_t;\n",
}


class TailnetDnsTest(unittest.TestCase):
    def test_lookups(self):
        lwip = lwip_source()
        if not lwip:
            self.skipTest("set IDF_PATH or LWIP_SOURCE_DIR for the lwIP host tests")
        cjson = cjson_dir()
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in FAKES.items():
                Path(tmp, name).write_text(text)
            binary = Path(tmp) / "dns"
            subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", *sanitizer_flags(),
                            "-DCONFIG_MUSE_CHARM_TAILNET=1", "-DLWIP_UDP=1", "-DLWIP_DNS=1", "-DMEMP_NUM_SYS_TIMEOUT=16",   # the firmware has no such limit
                            "-DLOCK_TCPIP_CORE=core_lock", "-DUNLOCK_TCPIP_CORE=core_unlock",
                            "-DLWIP_HOOK_IP4_ROUTE_SRC=ip4_route_src_hook", "-DLWIP_HOOK_DNS_EXTERNAL_RESOLVE=lwip_hook_dns_external_resolve",
                            "-include", Path(tmp, "dns_hook.h"),
                            *(f"-DGADGET_TCP_{name}={value}" for name, value in shipped_tcp().items()),
                            *(f"-I{path}" for path in (tmp, TESTS / "lwip_host", ROOT / "main/lwip_hooks", ROOT / "main",
                                                       lwip / "src/include", cjson)),
                            *tunnel_sources(self), TESTS / "tailnet_dns_harness.c", ROOT / "main/tailnet_dns.c", HOST_CJSON,
                            *(lwip / "src" / name for name in [*LWIP_CORE, "core/udp.c", "core/dns.c"]), "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=120)


if __name__ == "__main__":
    unittest.main()
