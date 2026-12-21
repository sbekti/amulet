/* The charm dials the configured development computer. Only this task touches TLS. */
#include "muse_wireless.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "charm.h"
#include "log_tee.h"
#include "muse_input.h"
#include "muse_console.h"
#include "muse_owner_keys.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "wifi_mgr.h"

#define KEY "debug_psk"
#define PORT 4556
#define PAIR_US (120 * 1000000LL)

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static RingbufHandle_t s_out;
static atomic_bool s_enabled, s_connected;
static atomic_uint s_generation;
static char s_host[CHARM_SERVER_CAP];
static uint8_t s_key[16];
static int64_t s_deadline;
static const char *s_error;

bool muse_wireless_enabled(void)
{
    return s_enabled;
}

static bool wanted(uint32_t *token)
{
    *token = s_generation;
    return s_connected;
}

static void log_line(const char *text, size_t len, size_t full, uint32_t token)
{
    if (s_connected && token == s_generation && len == full) xRingbufferSend(s_out, text, len, 0);
}

bool muse_wireless_snapshot(const void *data, size_t len)
{
    return s_connected && xRingbufferSend(s_out, data, len, 0) == pdTRUE;
}

void muse_bench_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    if (s_connected) {
        if (muse_console_host()) {
            va_list usb;
            va_copy(usb, args);
            vprintf(format, usb);
            va_end(usb);
        }
        char *text;
        int len = vasprintf(&text, format, args);
        if (len >= 0) {
            muse_wireless_snapshot(text, len);
            free(text);
        }
    } else {
        vprintf(format, args);
    }
    va_end(args);
}

static void hex(char *out, const uint8_t *bytes, size_t len)
{
    for (size_t i = 0; i < len; i++) sprintf(out + 2 * i, "%02x", bytes[i]);
}

static bool send_all(esp_tls_t *tls, const char *bytes, size_t len)
{
    while (len) {
        ssize_t n = esp_tls_conn_write(tls, bytes, len);
        if (n <= 0) return false;
        bytes += n;
        len -= n;
    }
    return true;
}

static void command(const char *line)
{
    if (muse_passcode_locked()) {
        muse_bench_printf("@error locked\n");
        return;
    }
    if (!strcmp(line, ">bench?")) {
        const esp_app_desc_t *app = esp_app_get_description();
        char sha[65];
        hex(sha, app->app_elf_sha256, 32);
        muse_power_t p = muse_state_power();
        muse_bench_printf("@bench {\"version\":\"%s\",\"sha\":\"%s\",\"trial\":%s,\"usb\":%s,"
                          "\"battery_pct\":%d,\"battery_mv\":%d,\"asleep\":%s,\"uptime_us\":%lld}\n",
                          app->version, sha, charm_trial() ? "true" : "false", p.usb ? "true" : "false",
                          p.battery_pct, p.battery_mv, muse_state_asleep() ? "true" : "false", esp_timer_get_time());
        return;
    }
    if (!strcmp(line, "p")) {
        if (!muse_ui_run_in_lvgl(muse_ui_wireless_snapshot, "")) muse_bench_printf("@ui.busy\n");
        return;
    }
    if (!strcmp(line, ">speaker=1") || !strcmp(line, ">speaker=0")) {
        muse_settings_set_speaker_on(line[9] == '1');
        muse_bench_printf("cmd %s -> ok\n", line + 1);
        return;
    }
    static const char *const words[] = {
        ">status", ">power", ">ambient", ">page?", ">page=face", ">wake", ">wake?", ">key=aux", ">ui?", ">ui.idle"
    };
    static const char *const prefixes[] = {
        ">press=", ">tap=home.", ">tap=set.", ">ui?name=", ">ui?text=", ">ui.tap=name=", ">ui.tap=text=", ">ui.idle="
    };
    bool allowed = false;
    for (size_t i = 0; i < sizeof(words) / sizeof(*words); i++) allowed |= !strcmp(line, words[i]);
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(*prefixes); i++) {
        allowed |= !strncmp(line, prefixes[i], strlen(prefixes[i]));
    }
    if (!allowed) muse_bench_printf("@error unsupported\n");
    else if (!muse_input_console_post(line + 1)) muse_bench_printf("@error busy\n");
}

static void session(esp_tls_t *tls)
{
    int fd;
    if (esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK || !send_all(tls, "AMULET/1\n", 9)) return;
    char line[256], buf[256];
    size_t used = 0;
    while (s_connected && wifi_mgr_is_connected() && !muse_passcode_locked()) {
        size_t len;
        char *bytes = xRingbufferReceiveUpTo(s_out, &len, 0, 4096);
        if (bytes) {
            bool ok = send_all(tls, bytes, len);
            vRingbufferReturnItem(s_out, bytes);
            if (!ok) return;
        }
        if (!esp_tls_get_bytes_avail(tls)) {
            fd_set read;
            FD_ZERO(&read);
            FD_SET(fd, &read);
            struct timeval timeout = { .tv_usec = bytes ? 0 : 50000 };
            int ready = select(fd + 1, &read, NULL, NULL, &timeout);
            if (ready < 0) return;
            if (!ready) continue;
        }
        ssize_t n = esp_tls_conn_read(tls, buf, sizeof(buf));
        if (n <= 0) return;
        for (int i = 0; i < n && s_connected; i++) {
            if (buf[i] == '\n') {
                line[used] = 0;
                command(line);
                used = 0;
            } else if (!buf[i] || buf[i] == '\r' || used == sizeof(line) - 1) {
                return;
            } else {
                line[used++] = buf[i];
            }
        }
    }
}

static bool store_key(const uint8_t *key)
{
    nvs_handle_t h;
    if (nvs_open(MUSE_SETTINGS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = key ? nvs_set_blob(h, KEY, key, sizeof(s_key)) : nvs_erase_key(h, KEY);
    if (!key && err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

static void stop(void)
{
    s_connected = false;
    s_enabled = false;
    s_generation++;
    s_deadline = 0;
    memset(s_key, 0, sizeof(s_key));
}

static void wireless_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_deadline && esp_timer_get_time() >= s_deadline) stop();
        bool enabled = s_enabled;
        unsigned generation = s_generation;
        uint8_t key[sizeof(s_key)];
        char host[sizeof(s_host)];
        memcpy(key, s_key, sizeof(key));
        strlcpy(host, s_host, sizeof(host));
        xSemaphoreGive(s_lock);
        if (enabled && wifi_mgr_is_connected() && !muse_passcode_locked()) {
            psk_hint_key_t psk = { .key = key, .key_size = sizeof(key), .hint = "amulet" };
            esp_tls_cfg_t cfg = { .psk_hint_key = &psk, .tls_version = ESP_TLS_VER_TLS_1_2, .timeout_ms = 5000 };
            esp_tls_t *tls = esp_tls_init();
            if (tls && esp_tls_conn_new_sync(host, strlen(host), PORT, &cfg, tls) == 1) {
                size_t len;
                void *stale;
                while ((stale = xRingbufferReceive(s_out, &len, 0))) vRingbufferReturnItem(s_out, stale);
                xSemaphoreTake(s_lock, portMAX_DELAY);
                if (generation == s_generation && (!s_deadline || esp_timer_get_time() < s_deadline)) {
                    if (s_deadline && !store_key(key)) {
                        stop();
                        s_error = "Couldn't save the pairing.";
                    } else {
                        s_deadline = 0;
                        s_connected = true;
                    }
                }
                xSemaphoreGive(s_lock);
                if (s_connected) session(tls);
                s_connected = false;
                s_generation++;
            }
            if (tls) esp_tls_conn_destroy(tls);
        }
        explicit_bzero(key, sizeof(key));
        ulTaskNotifyTake(pdTRUE, enabled ? pdMS_TO_TICKS(3000) : portMAX_DELAY);
    }
}

static void start(bool pair)
{
    static const log_tee_sink_t sink = { .line_bytes = 1024, .wanted = wanted, .line = log_line };
    const char *host = strstr(charm_server(), "://");
    if (!charm_server_enabled() || !host) return;
    host += 3;
    size_t n = strcspn(host, ":/");
    if (!n || n >= sizeof(s_host)) return;
    memcpy(s_host, host, n);
    s_host[n] = 0;
    /* One whole 480x480 RGB565 snapshot in base64, with room for concurrent log lines. */
    if (!s_out) s_out = xRingbufferCreateWithCaps(672 * 1024, RINGBUF_TYPE_BYTEBUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_out || !log_tee_add(&sink) ||
        (!s_task && xTaskCreate(wireless_task, "charm_wifi", 8192, NULL, 4, &s_task) != pdPASS)) {
        s_error = "Low memory. Restart and try again.";
        return;
    }
    if (pair) {
        esp_fill_random(s_key, sizeof(s_key));
        s_deadline = esp_timer_get_time() + PAIR_US;
    }
    s_enabled = true;
    s_error = NULL;
    xTaskNotifyGive(s_task);
}

void muse_wireless_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || !charm_server_enabled()) return;
    nvs_handle_t h;
    if (nvs_open(MUSE_SETTINGS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = sizeof(s_key);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (nvs_get_blob(h, KEY, s_key, &len) == ESP_OK && len == sizeof(s_key)) start(false);
    xSemaphoreGive(s_lock);
    nvs_close(h);
}

void muse_wireless_pair(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_enabled && wifi_mgr_is_connected()) start(true);
    xSemaphoreGive(s_lock);
}

void muse_wireless_forget(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    stop();
    s_error = store_key(NULL) ? NULL : "Couldn't erase the key. Retry Forget Computer.";
    xSemaphoreGive(s_lock);
}

void muse_wireless_note(char *out, size_t len)
{
    if (!s_lock) {
        strlcpy(out, "Wireless debugging unavailable.", len);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_deadline) {
        char key[33];
        hex(key, s_key, sizeof(s_key));
        snprintf(out, len, "Private pairing key\n%.8s %.8s\n%.8s %.8s", key, key + 8, key + 16, key + 24);
    } else {
        strlcpy(out, s_error ? s_error : s_connected ? "Connected." : s_enabled ? "Waiting for computer." :
                "Set a custom server and connect Wi-Fi. Pair only with a computer you trust to control this charm.", len);
    }
    xSemaphoreGive(s_lock);
}
