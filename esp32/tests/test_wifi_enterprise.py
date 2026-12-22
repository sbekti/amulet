# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Which servers an enterprise Wi-Fi join sends the password to.

Builds the real main/wifi_enterprise.c with Mbed TLS (tests/wifi_enterprise_harness.c)
and gives it certificate chains made here with openssl: only the certificate and
server name the person trusted pass, a renewed one from the same CA does, and
expired, broken or misnamed ones never do.
"""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from datetime import datetime, timezone
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402
from host_cjson import cjson_dir, require_cjson  # noqa: E402


ROOT = Path(__file__).resolve().parents[1]
FAKES = {
    "sdkconfig.h": "#define CONFIG_MUSE_ENTERPRISE_WIFI 1\n",
    "esp_err.h": "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n",
    "esp_attr.h": "#define EXT_RAM_BSS_ATTR\n",
    "esp_log.h": "#define ESP_LOGW(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n",
    "config_store.h": "#include <stdbool.h>\n#include <stddef.h>\n"
                      "bool config_get_str(const char *key, char *out, size_t cap);\n"
                      "bool config_set_str(const char *key, const char *value);\n"
                      "bool config_erase_key(const char *key);\n",
    "esp_eap_client.h": """#pragma once
#include <stdbool.h>
#include "esp_err.h"
#define ESP_EAP_TYPE_PEAP 4
esp_err_t esp_wifi_sta_enterprise_enable(void);
esp_err_t esp_wifi_sta_enterprise_disable(void);
esp_err_t esp_eap_client_set_identity(const unsigned char *text, int len);
esp_err_t esp_eap_client_set_username(const unsigned char *text, int len);
esp_err_t esp_eap_client_set_password(const unsigned char *text, int len);
esp_err_t esp_eap_client_set_eap_methods(int methods);
esp_err_t esp_eap_client_use_default_cert_bundle(bool use);
""",
    "esp_wifi.h": """#pragma once
#include "esp_private/wifi_os_adapter.h"
enum { WIFI_REASON_802_1X_AUTH_FAILED = 23, WIFI_REASON_BEACON_TIMEOUT = 200 };
""",
    "esp_private/wifi_os_adapter.h": """#pragma once
#include <stdint.h>
typedef struct {
    int32_t (*_task_create)(void *fn, const char *name, uint32_t stack, void *arg, uint32_t prio, void *task);
    void (*_task_delete)(void *task);
} wifi_osi_funcs_t;
extern wifi_osi_funcs_t g_wifi_osi_funcs;
""",
    "muse_stack.h": """#pragma once
#include <stdint.h>
typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef int BaseType_t;
typedef unsigned UBaseType_t;
#define pdPASS 1
#define tskNO_AFFINITY 0x7fffffff
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
typedef struct { TaskHandle_t worker; } muse_task_slot_t;
TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t muse_task_slot_run(muse_task_slot_t *slot, TaskFunction_t fn, const char *name, uint32_t stack,
                              void *arg, UBaseType_t prio, TaskHandle_t *task, BaseType_t core);
""",
}


def openssl(*args: str, **kwargs) -> str:
    return subprocess.run(["openssl", *args], check=True, capture_output=True, text=True, **kwargs).stdout


def certificate(tmp: Path, name: str, subject: str, issuer: str | None, *, days: str = "90", extensions: str = "") -> Path:
    """NAME.crt with its own key, signed by ISSUER's (None: by itself)."""
    key, crt, ext = (tmp / f"{name}.{end}" for end in ("key", "crt", "ext"))
    openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key))
    ext.write_text("[v3]\n" + (extensions or "basicConstraints=critical,CA:TRUE\n"))
    csr = openssl("req", "-new", "-key", str(key), "-subj", subject, "-utf8")
    signer = ["-CA", str(tmp / f"{issuer}.crt"), "-CAkey", str(tmp / f"{issuer}.key"), "-set_serial", str(len(name))] \
        if issuer else ["-signkey", str(key)]
    openssl("x509", "-req", *signer, "-days", days, "-sha256", "-extfile", str(ext), "-extensions", "v3",
            "-out", str(crt), input=csr)
    return crt


class WifiEnterpriseTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cc = shlex.split(os.environ.get("CC", "cc"))
        if not cc or shutil.which(cc[0]) is None or shutil.which("openssl") is None:
            raise unittest.SkipTest("C compiler or openssl not available")
        if not Path("/usr/include/mbedtls/ssl.h").exists():
            raise unittest.SkipTest("Mbed TLS's headers not available")
        holder = tempfile.TemporaryDirectory(prefix="wifi-enterprise-")
        cls.addClassCleanup(holder.cleanup)
        tmp = cls.tmp = Path(holder.name)

        server = "basicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n"
        root = certificate(tmp, "ca", "/O=Home/CN=Home Root CA", None)
        certificate(tmp, "ca2", "/O=Home/CN=Home Root CA", None)   # the same names, another key
        leaves = {
            "chain": certificate(tmp, "radius", "/O=Home/CN=radius.home.lan", "ca", extensions=server),
            "renewed": certificate(tmp, "radius-new", "/O=Home/CN=radius.home.lan", "ca", extensions=server),
            "other-name": certificate(tmp, "web", "/CN=web.home.lan", "ca", extensions=server),
            "expired": certificate(tmp, "radius-old", "/CN=radius.home.lan", "ca", days="-1", extensions=server),
            "no-cn": certificate(tmp, "dns", "/O=Home", "ca", extensions=server + "subjectAltName=DNS:dns.home.lan\n"),
        }
        for name, leaf in leaves.items():
            (tmp / f"{name}.pem").write_text(leaf.read_text() + root.read_text())
        imposter = certificate(tmp, "imposter", "/CN=radius.home.lan", "ca2", extensions=server)
        (tmp / "other-ca.pem").write_text(imposter.read_text() + (tmp / "ca2.crt").read_text())
        (tmp / "leaf.pem").write_text(leaves["chain"].read_text())
        # Signed by nobody: the last byte of the signature changed. And a NUL inside the name.
        der = bytearray(subprocess.run(["openssl", "x509", "-in", str(leaves["chain"]), "-outform", "DER"],
                                       check=True, capture_output=True).stdout)
        der[-1] ^= 1
        cls.write_der(tmp / "broken.pem", bytes(der), root)
        nul = certificate(tmp, "nul", "/CN=radius.home.lan?evil", "ca", extensions=server)
        der = subprocess.run(["openssl", "x509", "-in", str(nul), "-outform", "DER"], check=True, capture_output=True).stdout
        cls.write_der(tmp / "nul-name.pem", der.replace(b"lan?evil", b"lan\0evil"), root)

        sha = openssl("x509", "-in", str(root), "-noout", "-fingerprint", "-sha256").split("=")[1].strip().replace(":", "")
        ends = openssl("x509", "-in", str(leaves["chain"]), "-noout", "-enddate").split("=")[1].strip()
        end = datetime.strptime(ends, "%b %d %H:%M:%S %Y %Z").replace(tzinfo=timezone.utc)
        cls.env = {**os.environ, "CA_SHA256": sha, "EXPIRES": f"{end:%Y%m%d}"}

        fakes = tmp / "fakes"
        (fakes / "esp_private").mkdir(parents=True)
        for name, text in FAKES.items():
            (fakes / name).write_text(text)
        cls.binary = tmp / "harness"
        cjson = require_cjson(cjson_dir())
        built = subprocess.run(
            [*cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Dtime=fake_time", *sanitizer_flags(),
             "-I", str(fakes), "-I", str(cjson), "-I", str(ROOT / "main"), "-I", str(ROOT / "components" / "muse"),
             "-c", str(ROOT / "main" / "wifi_enterprise.c"), "-o", str(tmp / "enterprise.o")],
            capture_output=True, text=True)
        if not built.returncode:
            built = subprocess.run(
                [*cc, "-std=gnu11", "-Wall", "-Wextra", *sanitizer_flags(),
                 "-I", str(fakes), "-I", str(cjson), "-I", str(ROOT / "main"), "-I", str(ROOT / "components" / "muse"),
                 str(ROOT / "tests" / "wifi_enterprise_harness.c"), str(tmp / "enterprise.o"),
                 str(cjson / "cJSON.c"),
                 "-lmbedtls", "-lmbedx509", "-lmbedcrypto", "-lm", "-o", str(cls.binary)],
                capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stdout + built.stderr)

    @staticmethod
    def write_der(path: Path, der: bytes, root: Path) -> None:
        pem = subprocess.run(["openssl", "base64"], input=der, check=True, capture_output=True).stdout.decode()
        path.write_text(f"-----BEGIN CERTIFICATE-----\n{pem}-----END CERTIFICATE-----\n" + root.read_text())

    def run_case(self, case: str) -> None:
        ran = subprocess.run([str(self.binary), case, str(self.tmp)], capture_output=True, text=True, env=self.env)
        self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
        self.assertIn(f"PASS {case}", ran.stdout)

    def test_only_the_trusted_ca_and_server_name_get_the_password(self) -> None:
        self.run_case("trust")

    def test_a_server_that_sends_no_ca_has_its_own_certificate_trusted(self) -> None:
        self.run_case("leaf")

    def test_an_invalid_certificate_is_never_offered_for_trust(self) -> None:
        self.run_case("invalid")

    def test_a_certificate_the_trusted_ca_did_not_sign_is_refused(self) -> None:
        self.run_case("broken")

    def test_a_certificate_without_a_common_name_goes_by_its_dns_name(self) -> None:
        self.run_case("no_cn")

    def test_a_refused_sign_in_is_not_tried_again(self) -> None:
        self.run_case("refused")

    def test_forgetting_the_network_forgets_its_sign_in_and_trust(self) -> None:
        self.run_case("forget")

    def test_other_networks_leave_eap_off(self) -> None:
        self.run_case("off")

    def test_the_eap_task_runs_in_a_reusable_slot(self) -> None:
        self.run_case("task")


if __name__ == "__main__":
    unittest.main()
