/*
 * The App Store's list and downloads. apps.json and each app, named by its
 * SHA-256, are assets of the repository's "app-store" release, which the Publish
 * Apps workflow fills (tools/amulet/apps.py); Developer's Custom Update Server
 * can stand in for it.
 *
 * Clawdmeter's numbers come the same way, from the owner's computer (tools/amulet/usage).
 *
 * One request runs at a time. While the list loads it's the store task's, else
 * the app task's. If the App Store closes during a request, the store's task
 * frees the list when it's done, unless the App Store is open again by then.
 */

#include "muse_apps_online.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "muse_apps_priv.h"
#include "muse_charm_update.h"
#include "muse_settings.h"
#include "muse_wifi.h"

static const char *TAG = "muse_apps_online";

#define SERVER "https://github.com/sbekti/amulet/releases/download/app-store"
#define LIST_FILE "apps.json"
#define LIST_MAX_BYTES 8192   /* as tools/amulet/apps.py */
#define USAGE_MAX_BYTES 1024
#define TIMEOUT_MS 10000      /* each socket operation */
#define DEADLINE_MS 30000     /* the whole download, checked between redirects and reads */
#define CHUNK_BYTES 1024
#define SECTOR_BYTES 4096
#define SECTORS_DEADLINE_MS (10 * 60 * 1000)   /* megabytes, written to flash as they come */
#define TX_BUFFER_BYTES 2048  /* GitHub redirects to a signed URL of about 1 KB */
#define MAX_REDIRECTS 5
/* DMA-capable RAM free before a download may start: the 16 KB Noise needs to
 * send, 8 KB for the connection and 4 KB for Wi-Fi, as main/image_fetch.c. */
#define DMA_FREE_MIN (28 * 1024)

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;   /* s_busy, s_closed, and letting go of the list */
static bool s_busy;
static bool s_closed;   /* the App Store closed during the request */
static muse_apps_online_result_t s_result;
static muse_apps_online_t *s_list;
static int s_count;

/* The list, no longer kept here, for the caller to free outside the lock. */
static muse_apps_online_t *take_list(void)
{
    muse_apps_online_t *list = s_list;
    s_list = NULL;
    s_count = 0;
    return list;
}

void muse_apps_online_done(const char *code)
{
    static const struct {
        const char *code;
        muse_apps_online_result_t result;
    } results[] = {
        {"offline", MUSE_APPS_ONLINE_NO_WIFI},        {"no_answer", MUSE_APPS_ONLINE_NO_ANSWER},
        {"unavailable", MUSE_APPS_ONLINE_UNAVAILABLE}, {"interrupted", MUSE_APPS_ONLINE_INTERRUPTED},
        {"hash_mismatch", MUSE_APPS_ONLINE_DAMAGED},  {"not_found", MUSE_APPS_ONLINE_CHANGED},
        {"no_memory", MUSE_APPS_ONLINE_BUSY},         {"busy", MUSE_APPS_ONLINE_BUSY},
        {"no_space", MUSE_APPS_ONLINE_NO_SPACE},      {"too_many_apps", MUSE_APPS_ONLINE_TOO_MANY},
        {"storage_failed", MUSE_APPS_ONLINE_NOT_SAVED},
    };
    s_result = code ? MUSE_APPS_ONLINE_FAILED : MUSE_APPS_ONLINE_OK;
    for (size_t i = 0; code && i < sizeof(results) / sizeof(results[0]); i++) {
        if (!strcmp(code, results[i].code)) {
            s_result = results[i].result;
        }
    }
    portENTER_CRITICAL(&s_lock);
    muse_apps_online_t *unwanted = s_closed ? take_list() : NULL;
    s_busy = s_closed = false;
    portEXIT_CRITICAL(&s_lock);
    free(unwanted);
}

static void begin(void)
{
    portENTER_CRITICAL(&s_lock);
    s_busy = true;
    portEXIT_CRITICAL(&s_lock);
}

bool muse_apps_online_busy(void)
{
    portENTER_CRITICAL(&s_lock);
    bool busy = s_busy;
    portEXIT_CRITICAL(&s_lock);
    return busy;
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
    free(take_list());
    begin();
    if (!muse_apps_store_online_list()) {
        muse_apps_online_done("busy");
    }
}

bool muse_apps_online_open(void)
{
    portENTER_CRITICAL(&s_lock);
    bool running = s_busy;
    s_closed = false;
    portEXIT_CRITICAL(&s_lock);
    if (!running) {
        muse_apps_online_reload();
    }
    return running;
}

void muse_apps_online_install(const muse_apps_online_t *app)
{
    begin();
    if (!muse_apps_store_online_install(&app->app)) {
        muse_apps_online_done("busy");
    }
}

void muse_apps_online_close(void)
{
    portENTER_CRITICAL(&s_lock);
    s_closed = s_busy;
    muse_apps_online_t *unwanted = s_busy ? NULL : take_list();
    portEXIT_CRITICAL(&s_lock);
    free(unwanted);
}

/* The final response's status, or -1. ESP-IDF refuses a redirect from https to anything else. */
static int open_url(esp_http_client_handle_t client, int64_t deadline_us)
{
    for (int hops = 0;; hops++) {
        if (esp_http_client_open(client, 0) != ESP_OK || esp_http_client_fetch_headers(client) < 0) {
            return -1;
        }
        int status = esp_http_client_get_status_code(client);
        if (status < 300 || status >= 400) {
            return status;
        }
        if (hops == MAX_REDIRECTS || esp_timer_get_time() >= deadline_us || esp_http_client_set_redirection(client) != ESP_OK) {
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

/* An answer with a body: *size is its length. *client, if there is one, is the caller's to clean up, also after an error. */
static const char *open_file(const char *url, int64_t deadline_us, esp_http_client_handle_t *client, int64_t *size)
{
    *client = NULL;
    *size = 0;
    if (!muse_wifi_connected()) {
        return "offline";
    }
    if (heap_caps_get_free_size(MALLOC_CAP_DMA) < DMA_FREE_MIN) {
        ESP_LOGW(TAG, "too little memory to download %s", url);
        return "no_memory";
    }
    const esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = strncasecmp(url, "https://", 8) ? NULL : esp_crt_bundle_attach,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size_tx = TX_BUFFER_BYTES,
        .disable_auto_redirect = true,
    };
    *client = esp_http_client_init(&config);
    int status = *client ? open_url(*client, deadline_us) : -1;
    if (status == 200) {
        *size = esp_http_client_get_content_length(*client);
        return NULL;
    }
    ESP_LOGW(TAG, "couldn't download %s: HTTP %d", url, status);
    return status < 0 ? "no_answer" : status == 404 ? "not_found" : "unavailable";
}

/* What url has, NUL-ended past its *len bytes: exactly exact bytes, or with 0, up to max. */
static const char *fetch(const char *url, size_t exact, size_t max, uint8_t **out, size_t *len)
{
    *out = NULL;
    int64_t deadline_us = esp_timer_get_time() + DEADLINE_MS * 1000LL, size;
    esp_http_client_handle_t client;
    const char *code = open_file(url, deadline_us, &client, &size);
    if (!code && exact && size != (int64_t)exact) {
        code = "hash_mismatch";
    } else if (!code && (size <= 0 || size > (int64_t)max)) {
        code = "unavailable";
    } else if (!code) {
        *len = (size_t)size;
        *out = heap_caps_malloc(*len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        code = !*out ? "no_memory" : read_body(client, *out, *len, deadline_us) ? NULL : "interrupted";
        if (!code) {
            (*out)[*len] = '\0';
        }
    }
    if (client) {
        esp_http_client_cleanup(client);
    }
    if (code) {
        ESP_LOGW(TAG, "couldn't download %s: %s", url, code);
        free(*out);
        *out = NULL;
    }
    return code;
}

#define URL_BYTES (CHARM_SERVER_CAP + MUSE_APPS_SHA_HEX + 8)

/* A file of the release. */
static void asset_url(const char *file, char url[URL_BYTES])
{
    const char *server = charm_server_enabled() ? charm_server() : SERVER;
    size_t n = strlen(server);
    snprintf(url, URL_BYTES, "%s%s%s", server, n && server[n - 1] == '/' ? "" : "/", file);
}

static const char *fetch_asset(const char *file, size_t exact, uint8_t **out, size_t *len)
{
    char url[URL_BYTES];
    asset_url(file, url);
    return fetch(url, exact, exact ? exact : LIST_MAX_BYTES, out, len);
}

const char *muse_apps_online_fetch_sectors(const char *file, size_t bytes, bool (*take)(void *ctx, size_t at, const uint8_t *sector),
                                           void *ctx)
{
    char url[URL_BYTES];
    asset_url(file, url);
    int64_t deadline_us = esp_timer_get_time() + SECTORS_DEADLINE_MS * 1000LL, size;
    esp_http_client_handle_t client;
    const char *code = open_file(url, deadline_us, &client, &size);
    uint8_t *sector = heap_caps_malloc(SECTOR_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!code && size != (int64_t)bytes) code = "hash_mismatch";
    if (!code && !sector) code = "no_memory";
    for (size_t at = 0; !code && at < bytes; at += SECTOR_BYTES) {
        size_t n = bytes - at < SECTOR_BYTES ? bytes - at : SECTOR_BYTES;
        memset(sector, 0xFF, SECTOR_BYTES);
        if (!read_body(client, sector, n, deadline_us) || !take(ctx, at, sector)) code = "interrupted";
    }
    free(sector);
    if (client) {
        esp_http_client_cleanup(client);
    }
    return code;
}

const char *muse_apps_online_load(void)
{
    uint8_t *text;
    size_t len;
    const char *code = fetch_asset(LIST_FILE, 0, &text, &len);
    if (!code) {
        s_list = muse_apps_catalog_parse_online((const char *)text, &s_count);
        code = s_list ? NULL : "unavailable";
        free(text);
    } else if (!strcmp(code, "not_found")) {
        code = "unavailable";   /* no list at all: nothing to refresh */
    }
    return code;
}

const char *muse_apps_online_fetch_app(const char *sha256, size_t bytes, uint8_t **out)
{
    char file[MUSE_APPS_SHA_HEX + 6];
    size_t len;
    snprintf(file, sizeof(file), "%s.wasm", sha256);
    return fetch_asset(file, bytes, out, &len);
}

/* ---- Usage limits ---- */

void muse_apps_online_usage(int32_t op)
{
    char url[MUSE_USAGE_SERVER_CAP + 6];
    uint8_t *text = NULL;
    size_t len = 0;
    if (!muse_settings_usage_server(url)) {
        muse_apps_op_finish(op, GADGET_ERR_NOT_FOUND, NULL, 0);
        return;
    }
    strcat(url, "/usage");
    const char *code = fetch(url, 0, USAGE_MAX_BYTES, &text, &len);
    int32_t result = !code ? (int32_t)len : !strcmp(code, "offline") ? GADGET_ERR_OFFLINE : GADGET_ERR_FAILED;
    muse_apps_op_finish(op, result, text, len);
}
