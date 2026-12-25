#!/usr/bin/env python3
"""Switching to a network the person picked (app.c's app_wifi_switch()) on the real saved list (wifi_known.c): unless the
pick joins, every saved network, password and place is as before."""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_cjson import cjson_dir, cjson_source, require_cjson  # noqa: E402
from host_sanitizers import sanitizer_flags  # noqa: E402
from test_link_ota import function_source  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
JSON = cjson_dir()

HARNESS = r'''
#define main wifi_known_main
#include "link_wifi_known_harness.c"   /* its fake flash and helpers */
#undef main

#define ESP_LOGW(tag, ...) ((void)(tag))
static const char *TAG = "test";
typedef enum { APP_WIFI_JOINED, APP_WIFI_NOT_NEARBY, APP_WIFI_FAILED, APP_WIFI_BUSY } app_wifi_join_t;

#include <stdatomic.h>
static atomic_bool s_background_join;   /* the phone's setup may wait for the gate */
static bool on_air = true;   /* the connection in use */
static int joins;
static app_wifi_join_t outcome;
static const char *reason = "";
static char joining[33], joining_pass[65];
static void wifi_mgr_disconnect(void) { CHECK(s_background_join, "setup may take over from here"); on_air = false; }
static const char *wifi_mgr_last_join_failure(void) { CHECK(s_background_join, "...until the networks are back"); return reason; }
static app_wifi_join_t join_saved_with_gate_held(int timeout_ms, bool first_only) {
    CHECK(timeout_ms == 20000 && first_only && !on_air, "joins the pick alone, off the old network");
    load();
    snprintf(joining, sizeof(joining), "%s", s_list.nets[0].ssid);
    snprintf(joining_pass, sizeof(joining_pass), "%s", s_list.nets[0].password);
    joins++;
    return outcome;
}
static wifi_known_auth_t wifi_mgr_heard_network_auth(const char *ssid, bool with_password) {
    (void)ssid;
    return with_password ? WIFI_KNOWN_AUTH_PSK : WIFI_KNOWN_AUTH_OPEN;
}
static bool wifi_enterprise_save(const char *ssid, const char *username) { (void)ssid; (void)username; return false; }
static bool wifi_enterprise_forget(const char *ssid) { (void)ssid; return true; }
static void ui_set_wifi(const char *ssid) { (void)ssid; }
static void mbedtls_platform_zeroize(void *p, size_t n) { memset(p, 0, n); }

@FUNCTIONS@

static const char *why;

static app_wifi_join_t pick(const char *ssid, const char *password, app_wifi_join_t result, const char *failure) {
    on_air = true;
    joins = 0;
    outcome = result;
    reason = failure;
    return app_wifi_switch(ssid, password, false, 20000, &why);
}

static const char *password_of(const char *ssid) {
    load();
    for (int i = 0; i < s_list.count; i++) if (!strcmp(s_list.nets[i].ssid, ssid)) return s_list.nets[i].password;
    return NULL;
}

int main(void) {
    static const char *const HOME[] = { "Home", "Office" };
    fake_reset();
    remember("Office", "office-pass", 0);
    remember("Home", "home-pass", 0);

    /* A known one, with its stored password. */
    CHECK(pick("Office", "", APP_WIFI_JOINED, "") == APP_WIFI_JOINED && !strcmp(joining, "Office"), "joins the pick");
    CHECK(!strcmp(joining_pass, "office-pass") && !why[0], "with its stored password");
    expect_order((const char *const[]){ "Office", "Home" }, 2);
    CHECK(pick("Home", "", APP_WIFI_JOINED, "") == APP_WIFI_JOINED, "and back");

    /* Out of range: as before. */
    CHECK(pick("Office", "", APP_WIFI_FAILED, "not_found") == APP_WIFI_FAILED && !strcmp(why, "not_found"), "says why");
    expect_order(HOME, 2);

    /* A new one that doesn't join isn't kept; one that does is. */
    CHECK(pick("Cafe", "mistyped", APP_WIFI_FAILED, "wrong_password") == APP_WIFI_FAILED, "refused");
    CHECK(!strcmp(joining, "Cafe") && !strcmp(joining_pass, "mistyped") && !strcmp(why, "wrong_password"), "was tried");
    expect_order(HOME, 2);

    /* A wrong new password never replaces the one that works, for the network in use either. */
    pick("Office", "mistyped", APP_WIFI_FAILED, "wrong_password");
    CHECK(!strcmp(password_of("Office"), "office-pass"), "the pick's old password");
    pick("Home", "mistyped", APP_WIFI_FAILED, "wrong_password");
    CHECK(!strcmp(password_of("Home"), "home-pass"), "the old password of the network in use");
    expect_order(HOME, 2);

    /* The phone's setup cancels the join: as before too. */
    CHECK(pick("Office", "", APP_WIFI_BUSY, "") == APP_WIFI_BUSY, "cancelled");
    expect_order(HOME, 2);

    /* Nothing changes, and the connection stays, when the pick can't be saved or the saved ones can't be read. */
    s_unreadable = "password";
    CHECK(pick("Office", "", APP_WIFI_JOINED, "") == APP_WIFI_FAILED && on_air && !joins, "the list can't be read");
    s_unreadable = NULL;
    char password[80];
    memset(password, 'x', sizeof(password) - 1);
    password[sizeof(password) - 1] = '\0';
    CHECK(pick("Cafe", password, APP_WIFI_JOINED, "") == APP_WIFI_FAILED && on_air && !joins, "refused by the list");
    expect_order(HOME, 2);

    /* A full list: the oldest is only pushed out by a network that joined. */
    fake_reset();
    char names[WIFI_KNOWN_MAX][8];
    const char *full[WIFI_KNOWN_MAX];
    for (int i = WIFI_KNOWN_MAX - 1; i >= 0; i--) {
        snprintf(names[i], sizeof(names[i]), "N%d", i);
        full[i] = names[i];
        remember(names[i], "password", 0);
    }
    pick("Cafe", "mistyped", APP_WIFI_FAILED, "wrong_password");
    expect_order(full, WIFI_KNOWN_MAX);
    pick("Cafe", "password", APP_WIFI_JOINED, "");
    CHECK(load() == WIFI_KNOWN_MAX && !strcmp(s_list.nets[0].ssid, "Cafe") && !password_of(full[WIFI_KNOWN_MAX - 1]),
          "the pick first, the oldest gone");
    return 0;
}
'''


class WifiSwitchTest(unittest.TestCase):
    def test_a_pick_that_fails_changes_nothing(self) -> None:
        cc = shlex.split(os.environ.get("CC", "cc"))
        if not cc or shutil.which(cc[0]) is None:
            self.skipTest("C compiler unavailable")
        require_cjson(JSON)
        app = (ROOT / "main/app.c").read_text()
        functions = "\n".join(function_source(app, f"{signature}(") for signature in (
            "bool app_wifi_set_credentials", "app_wifi_join_t app_wifi_switch"))
        with tempfile.TemporaryDirectory() as tmp:
            source, binary = Path(tmp) / "switch.c", Path(tmp) / "switch"
            source.write_text(HARNESS.replace("@FUNCTIONS@", functions))
            compiled = subprocess.run(
                [*cc, "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-function", "-Werror=implicit-function-declaration",
                 *sanitizer_flags(), "-DCJSON_NESTING_LIMIT=16", "-I", str(JSON), "-I", str(ROOT / "tests/link_fakes"),
                 "-I", str(ROOT / "tests"), "-I", str(ROOT / "main"), str(source), str(ROOT / "main/wifi_known.c"),
                 str(ROOT / "components/network_proxy/network_proxy.c"), str(ROOT / "main/config_store.c"),
                 str(ROOT / "main/device_key.c"), *cjson_source(JSON), "-lm", "-o", str(binary)],
                cwd=ROOT, text=True, capture_output=True)
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            run = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
