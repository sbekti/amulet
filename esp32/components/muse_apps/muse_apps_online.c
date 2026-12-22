/*
 * The App Store's list and downloads. apps.json and each app, named by its
 * SHA-256, are assets of the repository's "apps" release, which the Publish
 * Apps workflow fills (tools/amulet/apps.py); Developer's Custom Update Server
 * can stand in for it.
 *
 * One request runs at a time, and s_state says whose the list is: the app
 * task's, or, while it loads, the store task's. If the store closes meanwhile,
 * the store's task frees the list when it's done.
 */

#include "muse_apps_online.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "muse_apps_priv.h"
#include "muse_charm_update.h"
#include "muse_wifi.h"

static const char *TAG = "muse_apps_online";

#define SERVER "https://github.com/sbekti/amulet/releases/download/apps"
#define LIST_FILE "apps.json"
#define LIST_MAX_BYTES 8192   /* as tools/amulet/apps.py */
#define TIMEOUT_MS 10000      /* each socket operation */
#define DEADLINE_MS 30000     /* the whole download, checked between reads */
#define CHUNK_BYTES 1024
#define TX_BUFFER_BYTES 2048  /* GitHub redirects to a signed URL of about 1 KB */
#define MAX_REDIRECTS 5
/* DMA-capable RAM free before a download may start: the 16 KB Noise needs to
 * send, 8 KB for the connection and 4 KB for Wi-Fi, as main/image_fetch.c. */
#define DMA_FREE_MIN (28 * 1024)

enum { IDLE, BUSY, ABANDONED };   /* ABANDONED: busy, and the store closed */
static atomic_int s_state;
static muse_apps_online_result_t s_result;
static muse_apps_online_t *s_list;
static int s_count;

static void free_list(void)
{
    free(s_list);
    s_list = NULL;
    s_count = 0;
}

void muse_apps_online_done(const char *code)
{
    static const struct {
        const char *code;
        muse_apps_online_result_t result;
    } results[] = {
        {"offline", MUSE_APPS_ONLINE_NO_WIFI},      {"not_found", MUSE_APPS_ONLINE_CHANGED},
        {"hash_mismatch", MUSE_APPS_ONLINE_CHANGED}, {"no_space", MUSE_APPS_ONLINE_NO_SPACE},
        {"too_many_apps", MUSE_APPS_ONLINE_TOO_MANY},
    };
    s_result = code ? MUSE_APPS_ONLINE_FAILED : MUSE_APPS_ONLINE_OK;
    for (size_t i = 0; code && i < sizeof(results) / sizeof(results[0]); i++) {
        if (!strcmp(code, results[i].code)) {
            s_result = results[i].result;
        }
    }
    int busy = BUSY;
    if (!atomic_compare_exchange_strong(&s_state, &busy, IDLE)) {
        free_list();
        atomic_store(&s_state, IDLE);
    }
}

bool muse_apps_online_busy(void)
{
    return atomic_load(&s_state) != IDLE;
}

muse_apps_online_result_t muse_apps_online_result(void)
{
    return s_result;
}

const muse_apps_online_t *muse_apps_online_list(int *count)
{
    *count = s_count;
    return s_list;
}

void muse_apps_online_reload(void)
{
    free_list();
    atomic_store(&s_state, BUSY);
    if (!muse_apps_store_online_list()) {
        muse_apps_online_done("busy");
    }
}

void muse_apps_online_open(void)
{
    int abandoned = ABANDONED;
    if (!atomic_compare_exchange_strong(&s_state, &abandoned, BUSY)) {
        muse_apps_online_reload();
    }
}

void muse_apps_online_install(const muse_apps_online_t *app)
{
    atomic_store(&s_state, BUSY);
    if (!muse_apps_store_online_install(&app->app)) {
        muse_apps_online_done("busy");
    }
}

void muse_apps_online_close(void)
{
    int busy = BUSY;
    if (!atomic_compare_exchange_strong(&s_state, &busy, ABANDONED) && busy == IDLE) {
        free_list();
    }
}

/* The final response's status, or -1. ESP-IDF refuses a redirect from https to anything else. */
static int open_url(esp_http_client_handle_t client)
{
    for (int hops = 0;; hops++) {
        if (esp_http_client_open(client, 0) != ESP_OK || esp_http_client_fetch_headers(client) < 0) {
            return -1;
        }
        int status = esp_http_client_get_status_code(client);
        if (status < 300 || status >= 400) {
            return status;
        }
        if (hops == MAX_REDIRECTS || esp_http_client_set_redirection(client) != ESP_OK) {
            return -1;
        }
        esp_http_client_close(client);
    }
}

static bool read_body(esp_http_client_handle_t client, uint8_t *out, size_t len, int64_t deadline_us)
{
    for (size_t have = 0; have < len;) {
        size_t want = len - have < CHUNK_BYTES ? len - have : CHUNK_BYTES;
        int n = esp_timer_get_time() < deadline_us ? esp_http_client_read(client, (char *)out + have, (int)want) : -1;
        if (n <= 0) {
            return false;
        }
        have += (size_t)n;
    }
    return true;
}

/* A file of the release, NUL-ended past its *len bytes: exactly exact bytes, or with 0, up to LIST_MAX_BYTES. */
static const char *fetch(const char *file, size_t exact, uint8_t **out, size_t *len)
{
    *out = NULL;
    if (!muse_wifi_connected()) {
        return "offline";
    }
    if (heap_caps_get_free_size(MALLOC_CAP_DMA) < DMA_FREE_MIN) {
        ESP_LOGW(TAG, "too little memory to download %s", file);
        return "no_memory";
    }
    char url[CHARM_SERVER_CAP + MUSE_APPS_SHA_HEX + 8];
    const char *server = charm_server_enabled() ? charm_server() : SERVER;
    size_t n = strlen(server);
    snprintf(url, sizeof(url), "%s%s%s", server, n && server[n - 1] == '/' ? "" : "/", file);
    const esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = strncasecmp(url, "https://", 8) ? NULL : esp_crt_bundle_attach,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size_tx = TX_BUFFER_BYTES,
        .disable_auto_redirect = true,
    };
    int64_t deadline_us = esp_timer_get_time() + DEADLINE_MS * 1000LL;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    int status = client ? open_url(client) : -1;
    int64_t size = status == 200 ? esp_http_client_get_content_length(client) : 0;
    const char *code = status == 404 ? "not_found" : "fetch_failed";
    if (exact && status == 200 && size != (int64_t)exact) {
        code = "hash_mismatch";
    } else if (size > 0 && size <= (int64_t)(exact ? exact : LIST_MAX_BYTES)) {
        *len = (size_t)size;
        *out = heap_caps_malloc(*len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (*out && read_body(client, *out, *len, deadline_us)) {
            (*out)[*len] = '\0';
            code = NULL;
        }
    }
    if (client) {
        esp_http_client_cleanup(client);
    }
    if (code) {
        ESP_LOGW(TAG, "couldn't download %s: HTTP %d, %s", file, status, code);
        free(*out);
        *out = NULL;
    }
    return code;
}

const char *muse_apps_online_load(void)
{
    uint8_t *text;
    size_t len;
    const char *code = fetch(LIST_FILE, 0, &text, &len);
    if (!code) {
        s_list = muse_apps_catalog_parse_online((const char *)text, &s_count);
        code = s_list ? NULL : "bad_list";
        free(text);
    } else if (!strcmp(code, "not_found")) {
        code = "fetch_failed";   /* no list at all: nothing to refresh */
    }
    return code;
}

const char *muse_apps_online_fetch_app(const char *sha256, size_t bytes, uint8_t **out)
{
    char file[MUSE_APPS_SHA_HEX + 6];
    size_t len;
    snprintf(file, sizeof(file), "%s.wasm", sha256);
    return fetch(file, bytes, out, &len);
}
