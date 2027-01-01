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

"""Run the production keeper through Wi-Fi stop/resume transitions on the host."""

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from test_link_ota import function_source

ROOT = Path(__file__).resolve().parents[1]


class MuseWifiKeeper(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        out = Path(cls.tmp.name)
        glue = (ROOT / "main/muse_glue.c").read_text()
        wifi = (ROOT / "main/wifi_mgr.c").read_text()
        constants = glue[glue.index("#define CONNECT_TIMEOUT_MS"):glue.index("_Static_assert")]
        code = r'''
#define CONFIG_HOMEHUB_WIFI_SSID ""
#define CONFIG_MUSE_CHARM_UI 1
#define CONFIG_BT_CTRL_MAIN_XTAL_PU_DURING_LIGHT_SLEEP 1
#define WIFI_OVERRIDE (CONFIG_HOMEHUB_WIFI_SSID[0] != '\0')
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <setjmp.h>
#include <string.h>
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdFALSE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY -1
#define BIT_LINK 1
#define BIT_MUSE 2
#define KEEP_BLE 1
#define KEEP_SAVE 2
#define KEEP_FORGET 4
#define KEEP_RELOAD 8
#define KEEP_WIFI 16
#define KEEP_PROXY 32
#define STACK_MONITOR_INIT 0
#define BIT_CONNECTED 1
#define BIT_GOT_IP 2
typedef int stack_monitor_t;
typedef void *TimerHandle_t;
enum { APP_WIFI_JOINED, APP_WIFI_NOT_NEARBY, APP_WIFI_FAILED, APP_WIFI_BUSY };
typedef int app_wifi_join_t;
static int s_ready, s_events;
static uint32_t s_creds_gen;
static bool s_inited = true;
/* wifi_mgr's reconnect generations: a reconnect armed in this one goes ahead. */
static atomic_uint s_link_gen = 1, s_kept_gen, s_armed_gen;
static atomic_bool s_connect_pending;
typedef void *SemaphoreHandle_t;
static SemaphoreHandle_t s_reconnect_mutex;
static int xSemaphoreTake(SemaphoreHandle_t m, int w) { (void)m; (void)w; return pdTRUE; }
static int xSemaphoreGive(SemaphoreHandle_t m) { (void)m; return pdTRUE; }
static atomic_bool s_sta_idle;
static bool wifi_on, connected, timer_pending, gate_busy;
static bool s_away, s_nap, s_ble_nap, s_left, s_chosen, s_joining, s_linked, s_editing;
static char s_ssid[33], s_failed[33], s_why[40];
static bool s_works, s_going_back, s_refused;
static TimerHandle_t s_reconnect_timer = (void *)1;
static int disconnects, connects, joins;
static jmp_buf tick_end;
typedef struct {
    bool on, saved, connected, timer, nap, ble_nap, busy;
} tick_t;
static tick_t ticks[4];
static unsigned nticks, at;

static void xEventGroupWaitBits(int a, int b, int c, int d, int e) {
    (void)a; (void)b; (void)c; (void)d; (void)e;
}
static void muse_clock_start_ntp(void) {}
static bool load_creds(void);
static bool setup_complete, ble_update, ble_wanted = true, away, radio = true;
static int radio_waits, last_wait;   // calls until the phone's link has closed
static bool config_setup_complete(void) { return setup_complete; }
static void muse_voice_phone_away(bool gone) { away = gone; }
static bool muse_settings_bluetooth_on(void) { return ble_wanted; }
static bool pairing, window_over;
static bool muse_ble_setup_window_open(void) { return pairing && !window_over; }
static bool muse_ble_setup_window_over(void) { return window_over; }
enum { OTA_OWNER_NONE, OTA_OWNER_WIFI, OTA_OWNER_BLE };
static int ota_owner(void) { return ble_update ? OTA_OWNER_BLE : OTA_OWNER_NONE; }
static bool ble_server_set_radio(bool on) {
    if (!on && radio_waits > 0) { radio_waits--; return false; }
    radio = on;
    return true;
}
static bool config_is_provisioned(void) { return true; }
static bool muse_settings_ble_on(void) { return pairing; }
static void muse_settings_set_ble_on(bool b) { pairing = b; }
static bool muse_settings_wifi_on(void) { return wifi_on; }
static void app_ble_companion_set(bool b) { (void)b; }
static bool none_nearby_lately(void) { return false; }
static bool wifi_mgr_is_connected(void) { return connected; }
static int xTimerStop(TimerHandle_t t, int w) {
    (void)t; (void)w; timer_pending = false; return 1;
}
/* No scan runs here: a reconnect that came due during one would wait (re-armed). */
static atomic_bool s_scanning;
static int xTimerChangePeriod(TimerHandle_t t, int p, int w) {
    (void)t; (void)p; (void)w; timer_pending = true; return 1;
}
static void esp_wifi_disconnect(void) { disconnects++; connected = false; }
static void xEventGroupClearBits(int a, int b) { (void)a; (void)b; }
static void esp_wifi_connect(void) { connects++; }
''' + function_source(wifi, "static unsigned new_link_gen(") + "\n" + function_source(wifi, "void wifi_mgr_disconnect(") + "\n" + function_source(
            wifi, "static void reconnect_timer_cb("
        ) + r'''
enum { MUSE_HISTORY_NAP };
static void muse_history_note(int kind, int value, const char *text) { (void)kind; (void)value; (void)text; }
static bool app_wifi_nap(void) {
    if (gate_busy) return false;
    wifi_mgr_disconnect(); return true;
}
static bool muse_state_asleep(void) { return false; }
static int64_t esp_timer_get_time(void) { return (at + 10LL) * 1000000; }
/* The networks a pick can meet: "Home" and "Office" work, "Gone" isn't there, "Cafe" refuses the password. */
static const char *join_failure = "", *home_failure;   /* home_failure: Home can't be joined either */
static const char *corp_problem;          /* Corp, an enterprise network, refuses the sign-in */
static char on_network[33];
static const char *failure_of(const char *ssid) {
    if (!strcmp(ssid, "Gone")) return "not_found";
    if (!strcmp(ssid, "Cafe")) return "wrong_password";
    if (!strcmp(ssid, "Corp") && corp_problem) return "wrong_password";
    return !strcmp(ssid, "Home") ? home_failure : NULL;
}
static const char *wifi_mgr_last_join_failure(void) { return join_failure; }
static void (*step)(uint32_t *pending);   /* a case that plays a person, in place of ticks */
static void (*during_join)(void);
static int firsts;                        /* joins of the first saved network alone */
static app_wifi_join_t app_wifi_join_saved(int timeout, bool first) {
    (void)timeout;
    if (gate_busy) return APP_WIFI_BUSY;
    firsts += first;
    if (during_join && !strcmp(s_ssid, "Gone")) return during_join(), join_failure = "not_found", APP_WIFI_FAILED;
    if (step && (join_failure = failure_of(s_ssid))) return joins++, APP_WIFI_FAILED;
    if (step) strcpy(on_network, s_ssid);
    assert(radio || !ble_wanted);   // Bluetooth is back before Wi-Fi
    joins++;
    // join_saved_networks cancels wifi_mgr's reconnects before scanning.
    wifi_mgr_disconnect();
    connected = true;
    return APP_WIFI_JOINED;
}
typedef struct { int type; } network_proxy_config_t;
static int s_lock;
typedef struct { unsigned char ssid[33]; } wifi_ap_record_t;
#define ESP_OK 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
static int s_proxy_result, s_saved_count = 1;
static bool s_proxy_pending, proxy_write_ok = true, proxy_read_ok = true;
static char s_proxy_ssid[33] = "Office", ap_ssid[33] = "Office";
static network_proxy_config_t s_proxy_next = {2}, active_proxy;
static struct { char ssid[33]; network_proxy_config_t proxy; bool hidden, forgotten; } s_saved[1] = {{"Office", {0}, false, false}};
static bool wifi_known_set_proxy(const char *ssid, const network_proxy_config_t *p) { (void)ssid; (void)p; return proxy_write_ok; }
static bool wifi_known_get_proxy(const char *ssid, network_proxy_config_t *p) { (void)ssid; *p = s_proxy_next; return proxy_read_ok; }
static int trial_ends;   /* a person's proxy change ends a Wi-Fi trial (wifi_known.h) */
static bool wifi_known_trial_end(void) { trial_ends++; return true; }
static bool network_proxy_equal(const network_proxy_config_t *a, const network_proxy_config_t *b) { return a->type == b->type; }
static void network_proxy_wipe(void *p, unsigned n) { memset(p, 0, n); }
static void network_proxy_set_active(const network_proxy_config_t *p) { active_proxy = *p; }
static int esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) { strcpy((char *)ap->ssid, ap_ssid); return ESP_OK; }
static char fail[48];   /* what the Wi-Fi page says */
static void set_fail(const char *s) { snprintf(fail, sizeof(fail), "%s", s); }
#undef strlcpy
#define strlcpy(d, s, n) ((size_t)snprintf((d), (n), "%s", (s)))
#define MUSE_WIFI_SAVED_MAX 1
#define MUSE_SSID_MAX 32
#define MUSE_PASS_MAX 64
#define MUSE_WIFI_USER_MAX 64
typedef struct { char ssid[MUSE_SSID_MAX + 1]; } muse_wifi_cert_t;
static char s_username[MUSE_WIFI_USER_MAX + 1];
static muse_wifi_cert_t s_trust;
static int trusts;
static bool wifi_enterprise_trust(const muse_wifi_cert_t *cert) { (void)cert; trusts++; return true; }
static const char *wifi_enterprise_problem(void) { return corp_problem; }
static char s_pass[MUSE_PASS_MAX + 1];
static unsigned s_edit_setup_gen, setup_gen;
static int creds_saves, forgets;
static bool gate_held;
static bool app_setup_gate_try(void) { if (gate_busy || gate_held) return false; return gate_held = true; }
static void app_setup_gate_give(void) { assert(gate_held); gate_held = false; }
static unsigned app_setup_generation(void) { return setup_gen; }
typedef enum { WIFI_KNOWN_AUTH_UNKNOWN, WIFI_KNOWN_AUTH_PSK, WIFI_KNOWN_AUTH_EAP } wifi_known_auth_t;
static bool wifi_known_lookup(const char *ssid, bool *found, wifi_known_auth_t *auth) {
    *found = true;
    *auth = !strcmp(ssid, "Corp") ? WIFI_KNOWN_AUTH_EAP : WIFI_KNOWN_AUTH_PSK;
    return true;
}
static char saved_first[33] = "Home";   /* the first saved network, in flash */
static bool load_creds(void) {
    if (!step || s_editing || !strcmp(s_ssid, saved_first)) return false;
    strcpy(s_ssid, saved_first);
    s_creds_gen++;
    return true;
}
static bool unsavable;
static bool app_wifi_set_credentials(const char *ssid, const char *username, const char *pass, bool hidden) {
    (void)username; (void)pass; (void)hidden;
    if (unsavable) return false;
    if (step) strcpy(saved_first, ssid);
    creds_saves++;
    return true;
}
static int switches;
static void (*during_switch)(void);
static bool taken_over, new_password_wrong;   /* the last: the pick has another password than the one saved */
/* As app.c's, tested in test_wifi_switch.py: the saved networks change only if the pick joins. */
static app_wifi_join_t app_wifi_switch(const char *ssid, const char *pass, bool hidden, int timeout_ms, const char **why) {
    (void)pass; (void)hidden; (void)timeout_ms;
    assert(gate_held && s_joining);
    switches++;
    *why = "";
    if (unsavable) return APP_WIFI_FAILED;
    wifi_mgr_disconnect();
    if (during_switch) during_switch();
    if (taken_over) return APP_WIFI_BUSY;
    if (new_password_wrong) return *why = "wrong_password", APP_WIFI_FAILED;
    if ((*why = failure_of(ssid))) return APP_WIFI_FAILED;
    *why = "";
    strcpy(saved_first, ssid);
    strcpy(on_network, ssid);
    connected = true;
    return APP_WIFI_JOINED;
}
static bool app_wifi_forget(const char *ssid) { (void)ssid; forgets++; return true; }
static bool wifi_mgr_cached_scan_has(const char *ssid) { (void)ssid; return false; }
static void stack_monitor_poll(stack_monitor_t *s) { (void)s; }
static void apply_tick(void) {
    tick_t *t = &ticks[at];
    wifi_on = t->on; s_ssid[0] = t->saved ? 's' : '\0';
    connected = t->connected; timer_pending = t->timer;
    s_nap = t->nap; s_ble_nap = t->ble_nap; gate_busy = t->busy;
    if (t->timer || t->connected) s_kept_gen = s_armed_gen = s_link_gen;   /* armed in the current generation */
}
static void xTaskNotifyWait(int a, unsigned b, uint32_t *pending, int wait) {
    (void)a; (void)b; last_wait = wait;
    // A scheduled callback runs after the keeper has observed this tick.
    if (timer_pending) {
        timer_pending = false;
        reconnect_timer_cb(s_reconnect_timer);
    }
    if (++at == nticks) longjmp(tick_end, 1);
    if (step) { *pending = 0; step(pending); return; }
    apply_tick();
    *pending = KEEP_WIFI;
}
''' + constants + function_source(glue, "static const char *sign_in_problem(") + function_source(glue, "static void note_failed(") + function_source(glue, "static void reload_creds(") + function_source(glue, "static void switch_network(") + function_source(glue, "static bool save_saved(") + function_source(glue, "static void save_proxy(") + function_source(glue, "static void keeper_task(") + r'''
static void run(void) {
    if (step) { wifi_on = connected = true; strcpy(s_ssid, saved_first); strcpy(on_network, saved_first); }
    else apply_tick();
    if (!setjmp(tick_end)) keeper_task(NULL);
}
/* A tap on a network, as op_wifi_sign_in() takes it, and the pass it wakes. */
static void pick(const char *ssid) {
    strcpy(s_ssid, ssid);
    s_creds_gen++;
    s_editing = s_chosen = true;
    s_failed[0] = '\0';
}
static const char *picks[8];   /* by pass; NULL: none */
static void pick_steps(uint32_t *pending) {
    if (picks[at]) { pick(picks[at]); *pending = KEEP_SAVE; }
    if (at == 3 && gate_busy) gate_busy = false;
}
static void drop_later(uint32_t *pending) { pick_steps(pending); if (at == 4) connected = false; }
static void pick_office(void) { pick("Office"); }
static void trust_corp(void) { strcpy(s_trust.ssid, "Corp"); pick("Corp"); }
static void led_reload(uint32_t *pending) { pick_steps(pending); *pending |= KEEP_RELOAD; }
int main(int argc, char **argv) {
    assert(argc == 2);
    uint32_t joined = 0;
    switch (atoi(argv[1])) {
    case 0: // OFF with no IP must still cancel the old retry.
        ticks[0] = (tick_t){ .saved = true, .timer = true };
        nticks = 1; run();
        assert(disconnects == 1 && connects == 0 && joins == 0);
        break;
    case 1: // Forgetting the last network while disconnected has the same rule.
        ticks[0] = (tick_t){ .on = true, .timer = true };
        nticks = 1; run();
        assert(disconnects == 1 && connects == 0 && joins == 0);
        break;
    case 2: // Stable OFF must not call the driver every keeper tick.
        ticks[0] = ticks[1] = ticks[2] = (tick_t){ .saved = true };
        nticks = 3; run();
        assert(disconnects == 1 && connects == 0 && joins == 0);
        break;
    case 3: // An association that finishes late while OFF is disconnected too.
        ticks[0] = (tick_t){ .saved = true };
        ticks[1] = (tick_t){ .saved = true, .connected = true };
        nticks = 2; run();
        assert(disconnects == 2 && !connected && connects == 0);
        break;
    case 4: // ON again rejoins; the next OFF transition cancels a new retry.
        ticks[0] = (tick_t){ .saved = true, .timer = true };
        ticks[1] = (tick_t){ .on = true, .saved = true };
        ticks[2] = (tick_t){ .saved = true, .timer = true };
        nticks = 3; run();
        assert(disconnects == 3 && connects == 0 && joins == 1);
        break;
    case 5: // A connected ON network needs no stop or reconnect.
        ticks[0] = ticks[1] = (tick_t){ .on = true, .saved = true, .connected = true };
        nticks = 2; run();
        assert(disconnects == 0 && connects == 0 && joins == 0 && connected);
        break;
    case 6: // Nap still stops once; a wake resumes the normal join path.
        ticks[0] = (tick_t){ .on = true, .saved = true, .timer = true, .nap = true };
        ticks[1] = (tick_t){ .on = true, .saved = true, .nap = true };
        ticks[2] = (tick_t){ .on = true, .saved = true };
        nticks = 3; run();
        assert(disconnects == 2 && connects == 0 && joins == 1 && connected);
        assert(!s_left);
        break;
    case 7: // OFF retries cancellation once the setup operation releases the gate.
        ticks[0] = (tick_t){ .on = true, .saved = true, .busy = true };
        ticks[1] = (tick_t){ .saved = true, .busy = true };
        ticks[2] = (tick_t){ .saved = true, .timer = true };
        nticks = 3; run();
        assert(disconnects == 1 && connects == 0 && joins == 0);
        break;
    case 8: // An initial provisioning join must not be disconnected while busy.
        ticks[0] = (tick_t){ .saved = true, .busy = true };
        nticks = 1; run();
        assert(disconnects == 0 && connects == 0 && joins == 0);
        break;
    case 9: { // Only a durably saved active-network proxy restarts the connection.
        connected = true; s_proxy_pending = true;
        int64_t next = 99; save_proxy(&next);
        assert(disconnects == 1 && next == 0 && active_proxy.type == 2);
        assert(!s_proxy_pending && s_proxy_result == 0 && s_saved[0].proxy.type == 2 && s_proxy_next.type == 0);
        assert(trial_ends == 1);   // the person's change, ended first: a revert never undoes it
        break;
    }
    case 10: { // Failed persistence/readback keeps the working connection intact.
        connected = true; s_proxy_pending = true; proxy_read_ok = false;
        int64_t next = 99; save_proxy(&next);
        assert(disconnects == 0 && next == 99 && active_proxy.type == 0);
        assert(!s_proxy_pending && s_proxy_result == -2 && s_proxy_next.type == 0);
        assert(trial_ends == 1);   // the person's change ended the trial before it was written
        break;
    }
    case 11: { // Editing another network never interrupts the active one.
        connected = true; strcpy(ap_ssid, "Home"); s_proxy_pending = true;
        int64_t next = 99; save_proxy(&next);
        assert(disconnects == 0 && next == 99 && active_proxy.type == 0);
        assert(!s_proxy_pending && s_proxy_result == 0 && s_saved[0].proxy.type == 2);
        break;
    }
    case 12: { // Wi-Fi changes made before the pairing changed hands are dropped, under the gate.
        s_editing = true; s_edit_setup_gen = 1; setup_gen = 2; s_saved[0].forgotten = true; strcpy(s_ssid, "Home");
        strcpy(s_trust.ssid, "Home");
        int64_t next = 99;
        assert(save_saved(KEEP_SAVE | KEEP_FORGET, &joined, &next));
        assert(!trusts && !s_trust.ssid[0]);
        assert(creds_saves == 0 && forgets == 0 && !gate_held && !s_editing && next == 99);
        break;
    }
    case 13: { // A busy gate writes nothing; the changes stay pending for the next pass.
        s_editing = true; gate_busy = true; strcpy(s_ssid, "Home");
        int64_t next = 99;
        assert(!save_saved(KEEP_SAVE, &joined, &next));
        assert(creds_saves == 0 && s_editing);
        break;
    }
    case 14: { // Changes made under the current setup are written.
        s_editing = true; s_edit_setup_gen = setup_gen = 3; s_saved[0].forgotten = true; strcpy(s_ssid, "Home");
        int64_t next = 99;
        assert(save_saved(KEEP_SAVE | KEEP_FORGET, &joined, &next));
        assert(creds_saves == 1 && forgets == 1 && !gate_held && !s_editing && !trusts);
        // A certificate goes to the network it was shown for, once.
        strcpy(s_trust.ssid, "Home");
        assert(save_saved(KEEP_SAVE, &joined, &next) && trusts == 1);
        assert(save_saved(KEEP_SAVE, &joined, &next) && trusts == 1);
        strcpy(s_trust.ssid, "Office");
        assert(save_saved(KEEP_SAVE, &joined, &next) && trusts == 1);
        break;
    }
    case 15: // A nap turns Bluetooth off, looking again until the phone's link has closed.
        setup_complete = true; radio_waits = 2;
        ticks[0] = ticks[1] = (tick_t){ .on = true, .saved = true, .nap = true, .ble_nap = true };
        nticks = 2; run();
        assert(radio && last_wait != portMAX_DELAY);
        ticks[0] = (tick_t){ .on = true, .saved = true, .nap = true, .ble_nap = true };
        at = 0; nticks = 1; run();
        assert(!radio && last_wait == portMAX_DELAY && s_left);
        ticks[0] = (tick_t){ .on = true, .saved = true };
        at = 0; joins = 0; run();
        assert(radio && joins == 1);
        break;
    case 16: // Each radio naps by itself. Bluetooth stays on before setup and under a Bluetooth update.
        nticks = 1; setup_complete = true;
        ticks[0] = (tick_t){ .on = true, .saved = true, .nap = true };
        run(); assert(radio && s_left && last_wait == portMAX_DELAY);
        ticks[0] = (tick_t){ .on = true, .saved = true, .connected = true, .ble_nap = true };
        at = 0; disconnects = 0; run(); assert(!radio && connected && !disconnects && !s_left);
        ticks[0] = (tick_t){ .on = true, .saved = true, .nap = true, .ble_nap = true };
        at = 0; run(); assert(!radio && s_left);
        at = 0; ble_update = true; run(); assert(radio && last_wait != portMAX_DELAY);   // looks again: off once it ends
        at = 0; setup_complete = ble_update = false; run(); assert(radio);
        // Switched off, it's off with the screen on too, and Talk doesn't wait for the phone. A charm that isn't set up needs it.
        ticks[0] = (tick_t){ .on = true, .saved = true };
        setup_complete = true;
        at = 0; ble_wanted = false; run(); assert(!radio && !away);
        at = 0; setup_complete = false; run(); assert(radio);
        at = 0; setup_complete = ble_wanted = true; run(); assert(radio);
        break;
    case 17: // Pair Phone ends after its 10 minutes, also while Wi-Fi naps.
        ticks[0] = (tick_t){ .on = true, .saved = true, .nap = true };
        nticks = 1; setup_complete = pairing = true;
        run(); assert(pairing && last_wait != portMAX_DELAY);
        at = 0; window_over = true; run(); assert(!pairing && last_wait == portMAX_DELAY);
        break;
    case 20: // A pick switches at once, and nothing rejoins after it.
        step = pick_steps; picks[1] = "Office"; nticks = 5; run();
        assert(switches == 1 && !joins && connected && !strcmp(on_network, "Office") && !strcmp(s_ssid, "Office"));
        assert(!s_chosen && !s_failed[0] && s_works);
        break;
    case 21: // One that can't be joined: back to the network from before, with the reason.
        step = pick_steps; picks[1] = "Gone"; nticks = 5; run();
        assert(switches == 1 && joins == 1 && firsts == 1 && !strcmp(on_network, "Home") && connected && !s_chosen);
        assert(!strcmp(s_failed, "Gone") && !strcmp(s_why, "Out of range") && !s_refused);
        break;
    case 22: // A wrong password says so, and an LED's reload in the same pass changes nothing.
        step = led_reload; picks[1] = "Cafe"; nticks = 5; run();
        assert(joins == 1 && !strcmp(on_network, "Home") && !strcmp(s_failed, "Cafe") && s_refused);
        break;
    case 23: // A busy setup gate: the connection stays until the switch can start.
        step = pick_steps; picks[1] = "Office"; gate_busy = true; nticks = 3; run();
        assert(connected && !disconnects && !switches && s_chosen);
        at = 0; nticks = 6; gate_busy = true; s_editing = s_chosen = false; run();   // free again on the third pass
        assert(switches == 1 && !joins && !strcmp(on_network, "Office"));
        break;
    case 24: // Another pick during the join is the one that counts.
        step = pick_steps; picks[1] = "Gone"; during_switch = pick_office; nticks = 2; run();
        assert(switches == 1 && !s_failed[0] && s_chosen && s_editing && !strcmp(s_ssid, "Office"));
        break;
    case 25: // Another pick right after a failure still has the way back.
        step = pick_steps; picks[1] = "Cafe"; picks[2] = "Gone"; nticks = 6; run();
        assert(switches == 2 && !strcmp(on_network, "Home") && connected && !strcmp(s_failed, "Gone"));
        break;
    case 26: // The network from before is gone too: the usual search takes over, and the reason stays the pick's.
        step = pick_steps; picks[1] = "Cafe"; home_failure = "not_found"; nticks = 6; run();
        assert(!connected && firsts == 1 && !s_works && !strcmp(s_failed, "Cafe"));
        break;
    case 27: // Can't be saved: the connection stays.
        step = pick_steps; picks[1] = "Office"; unsavable = true; nticks = 5; run();
        assert(connected && !disconnects && !joins && !s_chosen && !strcmp(s_failed, "Office") && !strcmp(s_ssid, "Home"));
        break;
    case 28: // The phone's setup took over: no reason, and no pick left.
        step = pick_steps; picks[1] = "Office"; taken_over = true; nticks = 2; run();
        assert(!s_chosen && !s_failed[0] && !firsts);
        break;
    case 29: // An enterprise network stays saved, to trust its certificate: joined the plain way.
        step = pick_steps; picks[1] = "Corp"; nticks = 6; run();
        assert(!switches && creds_saves == 1 && firsts == 1 && !strcmp(on_network, "Corp"));
        break;
    case 30: // Offline, another pick during the join: the reason isn't the new one's.
        step = pick_steps; picks[1] = "Cafe"; picks[3] = "Gone"; home_failure = "not_found"; during_join = pick_office; nticks = 4; run();
        assert(!strcmp(s_ssid, "Office") && !s_failed[0]);
        break;
    case 31: // A certificate trusted during a switch waits for the next pass.
        step = pick_steps; picks[1] = "Gone"; during_switch = trust_corp; nticks = 2; run();
        assert(!strcmp(s_trust.ssid, "Corp") && !trusts);
        break;
    case 32: // A wrong new password for the network in use: back on it with the old one, and it says so.
        step = pick_steps; picks[1] = "Home"; new_password_wrong = true; nticks = 4; run();
        assert(connected && !strcmp(on_network, "Home") && !strcmp(s_failed, "Home") && s_refused);
        at = 0; nticks = 7; step = drop_later; run();   // until it joins again by itself
        assert(connected && switches == 2 && !s_failed[0]);
        break;
    case 33: // An enterprise network whose sign-in is gone can't be saved: the connection stays, and it says so.
        step = pick_steps; picks[1] = "Corp"; unsavable = true; nticks = 5; run();
        assert(connected && !disconnects && !joins && !s_chosen && !strcmp(s_failed, "Corp") && !strcmp(s_ssid, "Home"));
        break;
    case 34: // An enterprise network's problem isn't another network's.
        step = pick_steps; picks[1] = "Gone"; home_failure = "not_found"; corp_problem = "Check certificate"; nticks = 4; run();
        assert(!connected && !strcmp(fail, "Can't connect. Trying again."));
        break;
    case 35: // It is its own.
        step = pick_steps; picks[1] = "Corp"; corp_problem = "Check certificate"; nticks = 4; run();
        assert(!connected && !strcmp(fail, corp_problem) && !strcmp(s_failed, "Corp") && !strcmp(s_why, corp_problem));
        break;
    default: return 2;
    }
    return 0;
}
'''
        source = out / "keeper.c"
        source.write_text(code)
        cls.binary = out / "keeper"
        command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                   "-Wextra", "-Werror", "-Wno-unused-parameter", "-I", str(out),
                   str(source), "-o", str(cls.binary)]
        compiled = subprocess.run(command, capture_output=True, text=True)
        if compiled.returncode:
            raise AssertionError(compiled.stdout + compiled.stderr)

    def run_case(self, case):
        result = subprocess.run([str(self.binary), str(case)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_off_cancels_pending_reconnect_without_ip(self):
        self.run_case(0)

    def test_no_saved_network_cancels_pending_reconnect(self):
        self.run_case(1)

    def test_stable_off_stops_only_once(self):
        self.run_case(2)

    def test_late_association_while_off_is_disconnected(self):
        self.run_case(3)

    def test_on_rejoins_and_next_off_cancels_again(self):
        self.run_case(4)

    def test_connected_on_is_unchanged(self):
        self.run_case(5)

    def test_nap_and_wake_still_work(self):
        self.run_case(6)

    def test_off_cancellation_retries_after_setup_releases_gate(self):
        self.run_case(7)

    def test_off_does_not_interrupt_setup_while_gate_is_busy(self):
        self.run_case(8)

    def test_saved_active_proxy_restarts_only_after_readback(self):
        self.run_case(9)

    def test_failed_proxy_save_keeps_working_connection(self):
        self.run_case(10)

    def test_another_networks_proxy_keeps_active_connection(self):
        self.run_case(11)

    def test_wifi_changes_from_before_a_reset_are_dropped(self):
        for case in (12, 13, 14):
            with self.subTest(case=case):
                self.run_case(case)

    def test_a_pick_switches_or_goes_back(self):
        for case in range(20, 36):
            with self.subTest(case=case):
                self.run_case(case)

    def test_bluetooth_has_a_nap_of_its_own(self):
        for case in (15, 16, 17):
            with self.subTest(case=case):
                self.run_case(case)


if __name__ == "__main__":
    unittest.main()
