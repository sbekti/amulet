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

#include "wifi_enterprise.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "config_store.h"
#include "esp_attr.h"
#include "esp_eap_client.h"
#include "esp_log.h"
#include "esp_private/wifi_os_adapter.h"
#include "esp_wifi.h"
#include "mbedtls/md.h"
#include "mbedtls/oid.h"
#include "mbedtls/ssl.h"
#include "muse_stack.h"
#include "muse_wifi.h"

static const char *TAG = "link.eap";

#define RECORD_KEY "wifi_eap"
#define RECORD_MAX 1024
#define CLOCK_SET 1704067200   // 2024-01-01: a time before it was never set

typedef enum { PROBLEM_NONE, PROBLEM_UNTRUSTED, PROBLEM_INVALID, PROBLEM_REFUSED } problem_t;

// The sign-in, as saved.
EXT_RAM_BSS_ATTR static struct {
    char ssid[MUSE_SSID_MAX + 1];
    char username[MUSE_WIFI_USER_MAX + 1];
    char server[MUSE_WIFI_NAME_MAX + 1];   // empty until a certificate is trusted
    char sha256[MUSE_WIFI_SHA256_LEN + 1];
} s_saved;

// The certificate the current join is checking: the EAP task writes it before it
// says so in s_problem, under s_lock.
EXT_RAM_BSS_ATTR static muse_wifi_cert_t s_seen;
static bool s_seen_valid;    // every certificate of the chain passed Mbed TLS so far
static bool s_seen_trusted;  // the top one has the trusted SHA-256
static volatile problem_t s_problem;
static volatile bool s_server_passed;
static bool s_on;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void set_problem(problem_t problem) {
    portENTER_CRITICAL(&s_lock);
    s_problem = problem;
    portEXIT_CRITICAL(&s_lock);
}

// ---- The saved sign-in -----------------------------------------------------

static void copy_json(const cJSON *root, const char *key, char *out, size_t cap) {
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, key));
    snprintf(out, cap, "%s", text ? text : "");
}

static void load(void) {
    if (s_saved.ssid[0]) return;
    char *text = malloc(RECORD_MAX);
    cJSON *root = text && config_get_str(RECORD_KEY, text, RECORD_MAX) ? cJSON_Parse(text) : NULL;
    free(text);
    copy_json(root, "ssid", s_saved.ssid, sizeof(s_saved.ssid));
    copy_json(root, "username", s_saved.username, sizeof(s_saved.username));
    copy_json(root, "server", s_saved.server, sizeof(s_saved.server));
    copy_json(root, "sha256", s_saved.sha256, sizeof(s_saved.sha256));
    cJSON_Delete(root);
}

static bool store(void) {
    cJSON *root = cJSON_CreateObject();
    char *text = root && cJSON_AddStringToObject(root, "ssid", s_saved.ssid)
                 && cJSON_AddStringToObject(root, "username", s_saved.username)
                 && cJSON_AddStringToObject(root, "server", s_saved.server)
                 && cJSON_AddStringToObject(root, "sha256", s_saved.sha256) ? cJSON_PrintUnformatted(root) : NULL;
    bool stored = text && config_set_str(RECORD_KEY, text);
    cJSON_free(text);
    cJSON_Delete(root);
    if (!stored) ESP_LOGW(TAG, "couldn't save the enterprise sign-in");
    set_problem(PROBLEM_NONE);
    return stored;
}

bool wifi_enterprise_save(const char *ssid, const char *username) {
    load();
    bool same = !strcmp(s_saved.ssid, ssid);
    if (!username) {
        if (same) set_problem(PROBLEM_NONE);
        return same;
    }
    if (!same) memset(&s_saved, 0, sizeof(s_saved));
    snprintf(s_saved.ssid, sizeof(s_saved.ssid), "%s", ssid);
    snprintf(s_saved.username, sizeof(s_saved.username), "%s", username);
    return store();
}

bool wifi_enterprise_forget(const char *ssid) {
    load();
    if (ssid && strcmp(s_saved.ssid, ssid) != 0) return true;
    memset(&s_saved, 0, sizeof(s_saved));
    set_problem(PROBLEM_NONE);
    return config_erase_key(RECORD_KEY);
}

bool wifi_enterprise_trust(const muse_wifi_cert_t *shown) {
    load();
    if (strcmp(s_saved.ssid, shown->ssid) != 0) return false;
    memcpy(s_saved.server, shown->server, sizeof(s_saved.server));
    memcpy(s_saved.sha256, shown->sha256, sizeof(s_saved.sha256));
    return store();
}

// ---- The server's certificate ----------------------------------------------

// A name's text, or "" for one that can't be shown or compared as it is.
static void copy_name(char out[MUSE_WIFI_NAME_MAX + 1], const mbedtls_x509_buf *name) {
    bool fits = name->len <= MUSE_WIFI_NAME_MAX && !memchr(name->p, '\0', name->len);
    snprintf(out, MUSE_WIFI_NAME_MAX + 1, "%.*s", fits ? (int)name->len : 0, (const char *)name->p);
}

static void common_name(char out[MUSE_WIFI_NAME_MAX + 1], const mbedtls_x509_name *name) {
    out[0] = '\0';
    for (; name; name = name->next) {
        if (MBEDTLS_OID_CMP(MBEDTLS_OID_AT_CN, &name->oid) == 0) copy_name(out, &name->val);
    }
}

static void server_name(char out[MUSE_WIFI_NAME_MAX + 1], const mbedtls_x509_crt *crt) {
    common_name(out, &crt->subject);
    for (const mbedtls_x509_sequence *alt = &crt->subject_alt_names; !out[0] && alt && alt->buf.p; alt = alt->next) {
        if ((alt->buf.tag & MBEDTLS_ASN1_TAG_VALUE_MASK) == MBEDTLS_X509_SAN_DNS_NAME) copy_name(out, &alt->buf);
    }
}

static bool sha256_hex(char out[MUSE_WIFI_SHA256_LEN + 1], const mbedtls_x509_buf *der) {
    uint8_t hash[MUSE_WIFI_SHA256_LEN / 2];
    if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), der->p, der->len, hash) != 0) return false;
    for (size_t i = 0; i < sizeof(hash); i++) snprintf(out + 2 * i, 3, "%02X", hash[i]);
    return true;
}

// Mbed TLS calls this for each certificate the server sent, from the top of the
// chain down to the server's own (depth 0), with what it found wrong in *flags.
// It knows no CA, so the top one, and only that one, is NOT_TRUSTED.
static int check_certificate(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags) {
    (void)ctx;
    if (*flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
        set_problem(PROBLEM_NONE);
        s_seen.ca = depth > 0;
        s_seen_valid = sha256_hex(s_seen.sha256, &crt->raw);
        s_seen_trusted = s_seen_valid && !strcmp(s_seen.sha256, s_saved.sha256);
        // Trusted by its SHA-256, so what it's signed with doesn't matter.
        *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_BAD_MD);
    }
    // The clock is set over Wi-Fi: until then, dates say nothing.
    if (time(NULL) < CLOCK_SET) *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    if (*flags) s_seen_valid = false;
    if (depth > 0) return 0;

    memcpy(s_seen.ssid, s_saved.ssid, sizeof(s_seen.ssid));
    server_name(s_seen.server, crt);
    common_name(s_seen.issuer, &crt->issuer);
    s_seen.year = crt->valid_to.year;
    s_seen.month = crt->valid_to.mon;
    s_seen.day = crt->valid_to.day;
    if (s_seen_valid && s_seen_trusted && !strcmp(s_seen.server, s_saved.server)) {
        s_server_passed = true;
        return 0;
    }
    *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
    set_problem(s_seen_valid && s_seen.server[0] ? PROBLEM_UNTRUSTED : PROBLEM_INVALID);
    return 0;
}

static int attach_check(void *conf) {
    // Mbed TLS checks nothing without a CA: an empty one, which signs nothing.
    EXT_RAM_BSS_ATTR static mbedtls_x509_crt no_ca;
    mbedtls_ssl_conf_verify(conf, check_certificate, NULL);
    mbedtls_ssl_conf_ca_chain(conf, &no_ca, NULL);
    return 0;
}

bool wifi_enterprise_untrusted(muse_wifi_cert_t *out) {
    portENTER_CRITICAL(&s_lock);
    bool untrusted = s_problem == PROBLEM_UNTRUSTED;
    if (untrusted) *out = s_seen;
    portEXIT_CRITICAL(&s_lock);
    return untrusted;
}

// ---- Joins -----------------------------------------------------------------

// ESP-IDF's hook for checking certificates (wpa_supplicant's eap.h, not a public
// header): esp_eap_client_use_default_cert_bundle() points it at the bundle.
extern int (*esp_crt_bundle_attach_fn)(void *conf);

bool wifi_enterprise_begin(const char *ssid, const char *password) {
    load();
    if (!s_saved.username[0] || strcmp(s_saved.ssid, ssid) != 0 || s_problem == PROBLEM_REFUSED) return false;
    set_problem(PROBLEM_NONE);
    s_server_passed = false;
    s_on = true;
    const unsigned char *username = (const unsigned char *)s_saved.username;
    int length = (int)strlen(s_saved.username);
    if (esp_eap_client_set_identity(username, length) != ESP_OK
        || esp_eap_client_set_username(username, length) != ESP_OK
        || esp_eap_client_set_password((const unsigned char *)password, (int)strlen(password)) != ESP_OK
        || esp_eap_client_set_eap_methods(ESP_EAP_TYPE_PEAP) != ESP_OK
        || esp_eap_client_use_default_cert_bundle(true) != ESP_OK) {
        wifi_enterprise_end();
        return false;
    }
    esp_crt_bundle_attach_fn = attach_check;
    return esp_wifi_sta_enterprise_enable() == ESP_OK;
}

void wifi_enterprise_end(void) {
    if (!s_on) return;
    esp_wifi_sta_enterprise_disable();
    s_on = false;
}

bool wifi_enterprise_stop(uint8_t reason) {
    if (s_server_passed && reason == WIFI_REASON_802_1X_AUTH_FAILED) set_problem(PROBLEM_REFUSED);
    return s_on && s_problem != PROBLEM_NONE;
}

const char *wifi_enterprise_problem(void) {
    switch (s_problem) {
    case PROBLEM_UNTRUSTED: return "Check certificate";
    case PROBLEM_INVALID: return "Server certificate isn't valid";
    case PROBLEM_REFUSED: return "Check username and password";
    default: return NULL;
    }
}

// ---- The EAP task ----------------------------------------------------------

// ESP-IDF makes it for each join, with 6 KB of internal RAM. In a slot its stack
// is PSRAM and stays (muse_stack.h).
#define EAP_TASK "wpa2T"
static muse_task_slot_t s_eap_task;
static int32_t (*s_task_create)(void *fn, const char *name, uint32_t stack, void *arg, uint32_t prio, void *task);
static void (*s_task_delete)(void *task);

static int32_t task_create(void *fn, const char *name, uint32_t stack, void *arg, uint32_t prio, void *task) {
    if (strcmp(name, EAP_TASK) != 0) return s_task_create(fn, name, stack, arg, prio, task);
    return muse_task_slot_run(&s_eap_task, (TaskFunction_t)fn, name, stack, arg, prio, task, tskNO_AFFINITY);
}

static void task_delete(void *task) {
    // The EAP task deletes itself as its last act: it returns to its slot.
    if (!task && s_eap_task.worker && xTaskGetCurrentTaskHandle() == s_eap_task.worker) return;
    s_task_delete(task);
}

void wifi_enterprise_init(void) {
    s_task_create = g_wifi_osi_funcs._task_create;
    s_task_delete = g_wifi_osi_funcs._task_delete;
    g_wifi_osi_funcs._task_create = task_create;
    g_wifi_osi_funcs._task_delete = task_delete;
}
