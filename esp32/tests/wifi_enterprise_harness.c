/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// The real main/wifi_enterprise.c and Mbed TLS against certificates made by
// tests/test_wifi_enterprise.py: which servers a join sends the password to.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/ssl.h"
#include "esp_eap_client.h"
#include "esp_wifi.h"
#include "muse_stack.h"
#include "muse_wifi.h"
#include "wifi_enterprise.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static char s_record[1024];   // NVS's wifi_eap
static int s_writes;
bool config_get_str(const char *key, char *out, size_t cap) {
    CHECK(!strcmp(key, "wifi_eap"));
    if (!s_record[0] || strlen(s_record) >= cap) return false;
    strcpy(out, s_record);
    return true;
}
bool config_set_str(const char *key, const char *value) {
    CHECK(!strcmp(key, "wifi_eap") && strlen(value) < sizeof(s_record));
    strcpy(s_record, value);
    s_writes++;
    return true;
}
bool config_erase_key(const char *key) {
    CHECK(!strcmp(key, "wifi_eap"));
    s_record[0] = '\0';
    return true;
}

// ESP-IDF's EAP client: turning it off clears what was set.
static struct { bool on, bundle; char identity[65], username[65], password[65]; int methods; } s_eap;
int (*esp_crt_bundle_attach_fn)(void *conf);
esp_err_t esp_wifi_sta_enterprise_enable(void) { s_eap.on = true; return ESP_OK; }
esp_err_t esp_wifi_sta_enterprise_disable(void) {
    memset(&s_eap, 0, sizeof(s_eap));
    esp_crt_bundle_attach_fn = NULL;
    return ESP_OK;
}
static esp_err_t set(char out[65], const unsigned char *text, int len) {
    memcpy(out, text, (size_t)len);
    out[len] = '\0';
    return ESP_OK;
}
esp_err_t esp_eap_client_set_identity(const unsigned char *t, int len) { return set(s_eap.identity, t, len); }
esp_err_t esp_eap_client_set_username(const unsigned char *t, int len) { return set(s_eap.username, t, len); }
esp_err_t esp_eap_client_set_password(const unsigned char *t, int len) { return set(s_eap.password, t, len); }
esp_err_t esp_eap_client_set_eap_methods(int methods) { s_eap.methods = methods; return ESP_OK; }
esp_err_t esp_eap_client_use_default_cert_bundle(bool use) { s_eap.bundle = use; return ESP_OK; }

// Tasks: the EAP task runs in its slot, every other one as before.
static const char *s_created, *s_slotted;
static int s_deleted;
static TaskHandle_t s_current;
static int32_t create(void *fn, const char *name, uint32_t stack, void *arg, uint32_t prio, void *task) {
    (void)fn; (void)stack; (void)arg; (void)prio; (void)task;
    s_created = name;
    return 1;
}
static void delete_task(void *task) { (void)task; s_deleted++; }
wifi_osi_funcs_t g_wifi_osi_funcs = { ._task_create = create, ._task_delete = delete_task };
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return s_current; }
BaseType_t muse_task_slot_run(muse_task_slot_t *slot, TaskFunction_t fn, const char *name, uint32_t stack,
                              void *arg, UBaseType_t prio, TaskHandle_t *task, BaseType_t core) {
    (void)fn; (void)stack; (void)arg; (void)prio; (void)core;
    s_slotted = name;
    *task = slot->worker = (TaskHandle_t)&s_slotted;
    return pdPASS;
}

static time_t s_now;
time_t fake_time(time_t *out) { (void)out; return s_now; }

// One TLS handshake as far as the server's certificate: whether the join goes on to send the password.
static bool handshake(const char *chain_path) {
    static const mbedtls_ssl_config empty;
    mbedtls_ssl_config conf = empty;
    mbedtls_x509_crt chain;
    uint32_t flags = 0;
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&chain);
    CHECK(s_eap.on && s_eap.bundle && esp_crt_bundle_attach_fn && esp_crt_bundle_attach_fn(&conf) == 0);
    CHECK(conf.ca_chain);   // Mbed TLS refuses to verify without one
    CHECK(mbedtls_x509_crt_parse_file(&chain, chain_path) == 0);
    int ret = mbedtls_x509_crt_verify(&chain, conf.ca_chain, NULL, NULL, &flags, conf.f_vrfy, conf.p_vrfy);
    CHECK((ret == 0) == (flags == 0));
    mbedtls_x509_crt_free(&chain);
    mbedtls_ssl_config_free(&conf);
    return ret == 0;
}

static bool join(const char *chain) {
    return wifi_enterprise_begin("Corp", "secret") && handshake(chain);
}

static const char *problem(void) { return wifi_enterprise_problem() ? wifi_enterprise_problem() : ""; }

static muse_wifi_cert_t shown(void) {
    muse_wifi_cert_t cert;
    CHECK(wifi_enterprise_untrusted(&cert));
    CHECK(!strcmp(problem(), "Check certificate"));
    return cert;
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    const char *which = argv[1];
    char path[10][512];
    static const char *const names[] = {"chain", "renewed", "other-name", "other-ca", "expired", "leaf",
                                        "broken", "no-cn", "nul-name"};
    enum { CHAIN, RENEWED, OTHER_NAME, OTHER_CA, EXPIRED, LEAF, BROKEN, NO_CN, NUL_NAME };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        snprintf(path[i], sizeof(path[i]), "%s/%s.pem", argv[2], names[i]);
    }
    muse_wifi_cert_t cert;
    s_now = time(NULL);
    wifi_enterprise_init();
    CHECK(!wifi_enterprise_begin("Corp", "secret") && !s_eap.on);   // no sign-in saved
    CHECK(wifi_enterprise_save("Corp", "ana"));

    if (!strcmp(which, "trust")) {
        CHECK(!join(path[CHAIN]));
        CHECK(!strcmp(s_eap.username, "ana") && !strcmp(s_eap.identity, "ana") && !strcmp(s_eap.password, "secret"));
        CHECK(s_eap.methods == ESP_EAP_TYPE_PEAP);
        cert = shown();
        CHECK(!strcmp(cert.ssid, "Corp") && !strcmp(cert.server, "radius.home.lan"));
        CHECK(!strcmp(cert.issuer, "Home Root CA") && cert.ca && strlen(cert.sha256) == 64);
        CHECK(!strcmp(cert.sha256, getenv("CA_SHA256")) && cert.year * 10000 + cert.month * 100 + cert.day == atoi(getenv("EXPIRES")));
        CHECK(wifi_enterprise_trust(&cert));
        CHECK(!wifi_enterprise_untrusted(&cert) && !problem()[0]);
        CHECK(join(path[CHAIN]) && !problem()[0]);
        CHECK(join(path[RENEWED]));
        int writes = s_writes;
        CHECK(join(path[CHAIN]) && s_writes == writes);   // a rejoin writes no flash
        // Another server of the same CA, and another CA with the same names.
        CHECK(!join(path[OTHER_NAME]) && !strcmp(shown().server, "web.home.lan"));
        CHECK(!join(path[OTHER_CA]) && !strcmp(shown().server, "radius.home.lan"));
        CHECK(join(path[CHAIN]));
        // Signing in again keeps the trust; another network has none.
        CHECK(wifi_enterprise_save("Corp", "ben") && join(path[CHAIN]) && !strcmp(s_eap.username, "ben"));
        CHECK(wifi_enterprise_save("Lab", "ben") && !wifi_enterprise_begin("Corp", "secret"));
        CHECK(wifi_enterprise_begin("Lab", "secret") && !handshake(path[CHAIN]));
        // Trust for a network that isn't the one signed in to is dropped.
        CHECK(!wifi_enterprise_trust(&cert));
    } else if (!strcmp(which, "leaf")) {
        CHECK(!join(path[LEAF]));
        cert = shown();
        CHECK(!cert.ca && wifi_enterprise_trust(&cert) && join(path[LEAF]));
        CHECK(!join(path[OTHER_CA]));
        CHECK(!join(path[CHAIN]));   // the top of the chain is its CA now: another certificate to check
    } else if (!strcmp(which, "invalid")) {
        CHECK(!join(path[CHAIN]) && (cert = shown(), wifi_enterprise_trust(&cert)));
        static const int bad[] = { EXPIRED, NUL_NAME };
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            CHECK(!join(path[bad[i]]));
            CHECK(!wifi_enterprise_untrusted(&cert) && !strcmp(problem(), "Server certificate isn't valid"));
        }
        // Before the clock is set, dates say nothing.
        s_now = 0;
        CHECK(join(path[EXPIRED]));
    } else if (!strcmp(which, "broken")) {
        // Not signed by the CA sent with it: a certificate of its own, never the trusted CA's.
        CHECK(!join(path[CHAIN]) && (cert = shown(), wifi_enterprise_trust(&cert)));
        CHECK(!join(path[BROKEN]) && !shown().ca && strcmp(shown().sha256, cert.sha256) != 0);
    } else if (!strcmp(which, "no_cn")) {
        CHECK(!join(path[NO_CN]) && !strcmp(shown().server, "dns.home.lan"));
    } else if (!strcmp(which, "refused")) {
        CHECK(!join(path[CHAIN]) && wifi_enterprise_stop(WIFI_REASON_802_1X_AUTH_FAILED));
        cert = shown();   // the certificate's fault, not the password's
        CHECK(wifi_enterprise_trust(&cert));
        // A server that never answers isn't a refusal; one that proved itself and says no is.
        CHECK(wifi_enterprise_begin("Corp", "old") && !wifi_enterprise_stop(WIFI_REASON_802_1X_AUTH_FAILED));
        CHECK(join(path[CHAIN]) && !wifi_enterprise_stop(WIFI_REASON_BEACON_TIMEOUT));
        CHECK(wifi_enterprise_stop(WIFI_REASON_802_1X_AUTH_FAILED));
        CHECK(!strcmp(problem(), "Check username and password"));
        CHECK(!wifi_enterprise_begin("Corp", "old") && !strcmp(problem(), "Check username and password"));
        CHECK(wifi_enterprise_save("Corp", NULL) && !problem()[0]);   // a new password: the same username
        CHECK(join(path[CHAIN]) && !strcmp(s_eap.username, "ana"));
        CHECK(!wifi_enterprise_save("Lab", NULL));                     // no username to keep for another network
    } else if (!strcmp(which, "forget")) {
        CHECK(!join(path[CHAIN]) && (cert = shown(), wifi_enterprise_trust(&cert)));
        CHECK(!join(path[OTHER_CA]) && wifi_enterprise_forget("Lab") && s_record[0]);   // another network
        shown();
        CHECK(wifi_enterprise_forget("Corp") && !s_record[0] && !problem()[0]);
        CHECK(!wifi_enterprise_trust(&cert) && !wifi_enterprise_begin("Corp", "secret"));
        CHECK(wifi_enterprise_save("Corp", "ana") && !join(path[CHAIN]));   // added again: its certificate is asked about
        CHECK(wifi_enterprise_forget(NULL) && !s_record[0]);                // every network
    } else if (!strcmp(which, "off")) {
        CHECK(join(path[CHAIN]) == false && s_eap.on);
        wifi_enterprise_end();
        CHECK(!s_eap.on && !esp_crt_bundle_attach_fn);
        shown();   // still there to check, on whatever network the charm is meanwhile
        CHECK(!wifi_enterprise_stop(WIFI_REASON_BEACON_TIMEOUT));   // which keeps its own retries
    } else if (!strcmp(which, "task")) {
        TaskHandle_t task = NULL;
        CHECK(g_wifi_osi_funcs._task_create(NULL, "wifi", 1, NULL, 1, &task) == 1 && !strcmp(s_created, "wifi"));
        g_wifi_osi_funcs._task_delete(NULL);
        CHECK(!s_slotted && s_deleted == 1);
        CHECK(g_wifi_osi_funcs._task_create(NULL, "wpa2T", 1, NULL, 1, &task) == 1 && !strcmp(s_slotted, "wpa2T"));
        CHECK(!strcmp(s_created, "wifi"));
        s_current = task;
        g_wifi_osi_funcs._task_delete(NULL);   // back to its slot
        CHECK(s_deleted == 1);
        g_wifi_osi_funcs._task_delete((void *)&s_current);
        CHECK(s_deleted == 2);
    } else {
        return 2;
    }
    printf("PASS %s\n", which);
    return 0;
}
