/* A paired computer connects to the charm. Only this task touches TLS. */
#include "muse_wireless.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "bootloader_common.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl_ciphersuites.h"
#include "nvs.h"
#include "charm.h"
#include "charm_pair.h"
#include "diagnostic_log.h"
#include "log_tee.h"
#include "mg_ble.h"
#include "muse_battery.h"
#include "muse_ble.h"
#include "muse_console.h"
#include "muse_input.h"
#include "muse_keep.h"
#include "muse_owner_keys.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_stack.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_voice.h"
#include "secure_random.h"
#include "wifi_mgr.h"
#if CONFIG_MUSE_CHARM_TAILNET
#include "muse_tailnet.h"
#endif

#define KEY "debug_psk"
#define PORT 4556
#define PAIR_US (120 * 1000000LL)
#define PAIR_TRIES 6   /* three PINs typed: the computer tries each twice (wireless.py) */
#define SETTLE_S 5
#define TAIL_S 15

static SemaphoreHandle_t s_lock;
static muse_task_slot_t s_slot;
static bool s_running;
static RingbufHandle_t s_out;
static atomic_bool s_enabled, s_connected;
static atomic_uint s_generation;
static atomic_uint s_dropped;
static uint8_t s_key[CHARM_PAIR_KEY_BYTES];
static char s_pin[7];         /* while pairing, until s_deadline */
static int64_t s_deadline;
static int s_tries;
static const char *s_error;

enum profile { DEBUGGING, IDLE, WIFI_ON, WIFI_NAP };
static const char *const profiles[] = { "debug", "idle", "wifi-on", "wifi-nap" };
static _Atomic enum profile s_profile;
static atomic_uint s_retrieve_until_s;
static atomic_uint s_hold_until_s;
static struct {
    char id[17];
    enum profile profile;
    int seconds;
    int64_t armed_us, wifi_start_us, wifi_end_us;
    muse_battery_counters_t start, end;
    struct conditions { bool saver, tailscale, phone; } conditions;   /* the same throughout a valid run */
    int rssi;   /* dBm at arming */
    bool valid;
} s_run;

static unsigned hold_seconds(void)
{
    unsigned until = s_hold_until_s;
    unsigned now = esp_timer_get_time() / 1000000;
    return until > now ? until - now : 0;
}

bool muse_wireless_nap(bool normal)
{
    enum profile profile = s_profile;
    if (!s_enabled || profile == IDLE) return normal;
    if (profile == DEBUGGING) {
        return normal && !hold_seconds() && esp_timer_get_time() / 1000000 >= s_retrieve_until_s;
    }
    return profile == WIFI_NAP;
}

static bool wanted(uint32_t *token)
{
    *token = s_generation;
    return s_connected;
}

static bool muse_wireless_write(const void *data, size_t len)
{
    if (!s_connected) return false;
    if (xRingbufferSend(s_out, data, len, 0) == pdTRUE) return true;
    s_dropped++;
    return false;
}

static void log_line(const char *text, size_t len, size_t full, uint32_t token)
{
    if (token != s_generation) return;
    if (len == full) muse_wireless_write(text, len);
    else s_dropped++;
}

/* Every printf() and puts() of the image, the console's replies among them, to the computer too (-Wl,--wrap in
 * CMakeLists.txt). */
static int print(const char *format, va_list args)
{
    if (!s_connected) return vprintf(format, args);
    if (muse_console_host()) {
        va_list usb;
        va_copy(usb, args);
        vprintf(format, usb);
        va_end(usb);
    }
    char *text;
    int len = vasprintf(&text, format, args);
    if (len >= 0) {
        muse_wireless_write(text, len);
        free(text);
    }
    return len;
}

int __wrap_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int len = print(format, args);
    va_end(args);
    return len;
}

int __wrap_puts(const char *text)
{
    return __wrap_printf("%s\n", text);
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

/* Batch the short USB-format lines into TLS records on the socket task. */
static struct {
    esp_tls_t *tls;
    char *data;
    size_t used;
} s_shot;

static bool snapshot_line(const void *data, size_t len)
{
    if (!s_connected || muse_passcode_locked() || len > 4096) return false;
    if (s_shot.used + len > 4096) {
        if (!send_all(s_shot.tls, s_shot.data, s_shot.used)) {
            s_connected = false;
            return false;
        }
        s_shot.used = 0;
    }
    memcpy(s_shot.data + s_shot.used, data, len);
    s_shot.used += len;
    return true;
}

/* esp_ota_get_state_partition maps flash, unsafe on a PSRAM stack. As in
 * running_image_rollback_pending(), read otadata directly. Require positive
 * confirmation here. The internal-stack update worker rechecks charm_trial(). */
static bool bench_confirmed(void)
{
    const esp_partition_t *app = esp_ota_get_running_partition();
    const esp_partition_t *data = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_DATA_OTA, NULL);
    unsigned slots = esp_ota_get_app_partition_count();
    if (!app || !data || data->encrypted || !slots) return false;
    unsigned slot = app->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN;
    if (slot >= slots) return false;
    bool confirmed = false;
    for (unsigned i = 0; i < 2; ++i) {
        esp_ota_select_entry_t entry;
        if (esp_partition_read(data, i * data->erase_size, &entry, sizeof(entry)) != ESP_OK) return false;
        if (!bootloader_common_ota_select_valid(&entry) || (entry.ota_seq - 1) % slots != slot) continue;
        if (entry.ota_state != ESP_OTA_IMG_VALID) return false;
        confirmed = true;
    }
    return confirmed;
}

static struct conditions conditions(void)
{
    struct conditions now = { .saver = muse_battery_saver(), .phone = mg_ble_connected() };
#if CONFIG_MUSE_CHARM_TAILNET
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    now.tailscale = state.enabled;
#endif
    return now;
}

static bool conditions_kept(void)
{
    struct conditions was = s_run.conditions, now = conditions();
    bool ble_off = s_run.profile == WIFI_NAP && (was.saver || !muse_settings_nap_keeps_ble());
    return was.saver == now.saver && was.tailscale == now.tailscale && (was.phone && !ble_off) == now.phone;
}

static bool idle_on_battery(void)
{
#if CONFIG_MUSE_CHARM_TAILNET
    /* Not while Tailscale starts, stops or fails. Without Wi-Fi it can only wait. */
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    if (state.enabled ? wifi_mgr_is_connected() && strcmp(state.status, "Connected") : strcmp(state.status, "Off")) {
        return false;
    }
#endif
    return muse_state_on_battery_real() && muse_state_asleep() && muse_state_mode(NULL) == MUSE_MODE_IDLE &&
           muse_voice_resting() && !charm_busy() && bench_confirmed() && !muse_passcode_locked();
}

/* One in-memory result, owned by the socket task. Only a complete ACK arms the timer. */
static void arm(esp_tls_t *tls, const char *args)
{
    char id[17], name[16], extra;
    int seconds;
    enum profile profile = DEBUGGING;
    /* The hyphen goes first: picolibc doesn't match one at the end of a set. */
    if (sscanf(args, "%16[0-9a-f],%15[-a-z],%4d%c", id, name, &seconds, &extra) == 3 &&
        strlen(id) == 16 && seconds >= 10 && seconds <= 3600 && idle_on_battery()) {
        for (int i = IDLE; i <= WIFI_NAP; i++) {
            if (!strcmp(name, profiles[i])) profile = i;
        }
    }
    if (!profile || !strcmp(id, s_run.id)) {
        printf("@armed {\"error\":\"Require new ID, supported profile, confirmed idle asleep on battery\"}\n");
        return;
    }
    int wake = muse_keep_wake_in_s();
    if (wake >= 0 && wake <= seconds + SETTLE_S + TAIL_S) {
        printf("@armed {\"error\":\"Countdown may wake the charm during this run\"}\n");
        return;
    }
    char ack[96];
    int len = snprintf(ack, sizeof(ack), "@armed {\"id\":\"%s\",\"seconds\":%d}\n", id, seconds);
    int64_t now = esp_timer_get_time();
    if (send_all(tls, ack, len)) {
        memset(&s_run, 0, sizeof(s_run));
        strcpy(s_run.id, id);
        s_run.profile = profile;
        s_run.seconds = seconds;
        s_run.armed_us = now;
        s_run.conditions = conditions();
        wifi_ap_record_t ap;
        s_run.rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
        s_profile = profile;
    }
    s_connected = false;
}

static void measure(void)
{
    vTaskDelay(pdMS_TO_TICKS(SETTLE_S * 1000));   /* allow the station to leave before the first snapshot */
    s_run.wifi_start_us = wifi_mgr_connected_at_us();
    s_run.valid = idle_on_battery() && conditions_kept();
    s_run.start = muse_battery_counters();
    vTaskDelay(pdMS_TO_TICKS((s_run.seconds + TAIL_S) * 1000));
    s_run.end = muse_battery_counters();
    s_run.wifi_end_us = wifi_mgr_connected_at_us();
    s_run.valid &= idle_on_battery() && s_enabled && conditions_kept();
    /* Match the host's reconnect deadline. No radio demand during the measured window. */
    s_retrieve_until_s = esp_timer_get_time() / 1000000 + 90;
    s_profile = DEBUGGING;
}

static void result(void)
{
    muse_battery_counters_t a = s_run.start, b = s_run.end;
    printf("@measure {\"id\":\"%s\",\"profile\":\"%s\",\"valid\":%s,\"ready\":%s,\"armed_us\":%lld,"
                      "\"saver\":%s,\"tailscale\":%s,\"phone\":%s,\"rssi\":%d,"
                      "\"start_us\":%lld,\"end_us\":%lld,\"wifi_start_us\":%lld,\"wifi_end_us\":%lld,"
                      "\"off_us\":%lld,\"rest_us\":%lld,\"slept_us\":%lld,\"sleeps\":%lu}\n",
                      s_run.id, profiles[s_run.profile], s_run.valid ? "true" : "false",
                      idle_on_battery() ? "true" : "false", s_run.armed_us,
                      s_run.conditions.saver ? "true" : "false", s_run.conditions.tailscale ? "true" : "false",
                      s_run.conditions.phone ? "true" : "false", s_run.rssi,
                      a.at_us, b.at_us, s_run.wifi_start_us, s_run.wifi_end_us, b.off_us - a.off_us,
                      b.rest_us - a.rest_us, b.slept_us - a.slept_us, (unsigned long)(b.sleeps - a.sleeps));
}

/* Software Update's buttons, and Custom Update Server: update.server=URL turns it on, without URL off. */
static void update(const char *line)
{
    bool ok = false;
    if (!strcmp(line, ">update?")) {
        ok = true;
    } else if (bench_confirmed()) {
        if (!strcmp(line, ">update.check")) {
            ok = charm_start(CHARM_CHECK);
        } else if (!strcmp(line, ">update.install")) {
            ok = charm_install(NULL);
        } else if (!strcmp(line, ">update.switch")) {
            ok = charm_start(CHARM_SWITCH);
        } else if (!strncmp(line, ">update.server=", 15)) {
            ok = charm_set_server(line[15], line[15] ? line + 15 : charm_server());
        } else if (!strncmp(line, ">update.install=", 16)) {
            const char *hex_sha = line + 16;
            if (strlen(hex_sha) == 64 && strspn(hex_sha, "0123456789abcdef") == 64) {
                uint8_t sha[32];
                for (size_t i = 0; i < sizeof(sha); i++) {
                    char pair[] = { hex_sha[2 * i], hex_sha[2 * i + 1], 0 };
                    sha[i] = strtoul(pair, NULL, 16);
                }
                ok = charm_install(sha);
            }
        }
    }
    bool busy = charm_busy();
    charm_status_t status;
    charm_status(&status);
    printf("@update {\"ok\":%s,\"busy\":%s,\"available\":%s,\"failed\":%s,\"version\":\"%s\",\"other\":\"%s\","
                      "\"custom\":%s,\"server\":\"%s\",\"message\":\"%s\"}\n",
                      ok ? "true" : "false", busy ? "true" : "false",
                      status.phase == CHARM_AVAILABLE ? "true" : "false",
                      status.phase == CHARM_FAILED ? "true" : "false", status.version, status.other,
                      charm_server_enabled() ? "true" : "false", charm_server(), status.message);
}

/* What erases the charm, changes its accounts, networks or passcode, or cuts it off. */
static const char *const cable_only[] = {
    ">setup.", ">wifi.", ">wifi_proxy", ">hatch.", ">sdk", ">pair.", ">ble.forget", ">safe", ">power.off", ">pass clear", ">dev=",
};

/* The log kept in memory, from before the computer connected. */
static void recent_log(esp_tls_t *tls)
{
    diagnostic_log_snapshot_t log;
    if (!diagnostic_log_snapshot(&log)) {
        printf("@error no log\n");
        return;
    }
    if (!send_all(tls, log.data, log.len)) s_connected = false;
    diagnostic_log_snapshot_free(&log);
}

static void command(esp_tls_t *tls, char *line)
{
    if (muse_passcode_locked()) {
        printf("@error locked\n");
        return;
    }
    if (!strncmp(line, ">update", 7)) {
        update(line);
        return;
    }
    if (!strncmp(line, ">measure=", 9)) {
        arm(tls, line + 9);
        return;
    }
    if (!strcmp(line, ">measure?")) {
        result();
        return;
    }
    bool hold = !strcmp(line, ">wifi.hold=1");
    if (hold || !strcmp(line, ">wifi.hold=0")) {
        s_hold_until_s = hold ? esp_timer_get_time() / 1000000 + 15 * 60 : 0;
        printf("@wifi.hold {\"seconds\":%u}\n", hold_seconds());
        return;
    }
    if (!strcmp(line, ">bench?")) {
        const esp_app_desc_t *app = esp_app_get_description();
        const esp_partition_t *running = esp_ota_get_running_partition();
        const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
        char sha[65];
        hex(sha, app->app_elf_sha256, 32);
        muse_power_t p = muse_state_power();
        printf("@bench {\"version\":\"%s\",\"sha\":\"%s\",\"trial\":%s,\"usb\":%s,"
                          "\"slot\":\"%s\",\"update_slot\":\"%s\",\"wifi_hold_s\":%u,"
                          "\"wake_in_s\":%d,\"saver\":%s,"
                          "\"battery_pct\":%d,\"battery_mv\":%d,\"charging\":%s,\"charge_done\":%s,\"charge_hot\":%s,\"asleep\":%s,\"uptime_us\":%lld,"
                          "\"internal_free\":%u,\"psram_free\":%u,\"stack_free_min\":%u,\"dropped\":%u}\n",
                          app->version, sha, bench_confirmed() ? "false" : "true", p.usb ? "true" : "false",
                          running ? running->label : "", target ? target->label : "", hold_seconds(),
                          muse_keep_wake_in_s(), muse_battery_saver() ? "true" : "false",
                          p.battery_pct, p.battery_mv, p.charging ? "true" : "false",
                          p.charge_done ? "true" : "false", p.charge_hot ? "true" : "false", muse_state_asleep() ? "true" : "false", esp_timer_get_time(),
                          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                          (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
                          (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)s_dropped);
        return;
    }
    if (!strcmp(line, ">log.recent")) {
        recent_log(tls);
        return;
    }
    if (!strcmp(line, "p")) {
        s_shot.tls = tls;
        s_shot.data = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_shot.used = 0;
        if (!s_shot.data || !muse_ui_wireless_snapshot(snapshot_line)) printf("@ui.busy\n");
        else if (s_connected && !muse_passcode_locked() && !send_all(tls, s_shot.data, s_shot.used)) s_connected = false;
        free(s_shot.data);
        return;
    }
    for (size_t i = 0; i < sizeof(cable_only) / sizeof(*cable_only); i++) {
        if (!strncmp(line, cable_only[i], strlen(cable_only[i]))) {
            printf("@error needs the USB cable\n");
            return;
        }
    }
    if (!strcmp(line, ">nap")) s_hold_until_s = s_retrieve_until_s = 0;   /* now, whatever a tool asked for before */
    /* As the USB console runs it (serial_task in muse_input.c). */
    if (*line == '>' && !muse_input_console_line(line + 1)) muse_ble_command(line + 1, MUSE_LINE_WIRELESS);
}

static uint32_t tailnet_ip(void);

static void session(esp_tls_t *tls, uint32_t vpn)
{
    int fd;
    if (esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK || !send_all(tls, "AMULET/1\n", 9)) return;
    static EXT_RAM_BSS_ATTR char line[1024];   /* the USB console's: an app arrives in 768-character pieces */
    char buf[256];
    size_t used = 0;
    while (s_connected && wifi_mgr_is_connected() && !muse_passcode_locked() &&
           (!vpn || tailnet_ip() == vpn)) {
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
            struct timeval timeout = { .tv_usec = bytes ? 0 : 10000 };
            int ready = select(fd + 1, &read, NULL, NULL, &timeout);
            if (ready < 0) return;
            if (!ready) continue;
        }
        ssize_t n = esp_tls_conn_read(tls, buf, sizeof(buf));
        if (n <= 0) return;
        for (int i = 0; i < n && s_connected; i++) {
            if (buf[i] == '\n') {
                if (vpn && tailnet_ip() != vpn) return;
                line[used] = 0;
                command(tls, line);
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
    s_retrieve_until_s = 0;
    memset(s_key, 0, sizeof(s_key));
    memset(s_pin, 0, sizeof(s_pin));
}

static uint32_t station_ip(void)
{
    esp_netif_ip_info_t info;
    esp_netif_t *sta = wifi_mgr_get_netif();
    return sta && esp_netif_get_ip_info(sta, &info) == ESP_OK ? info.ip.addr : 0;
}

static uint32_t tailnet_ip(void)
{
#if CONFIG_MUSE_CHARM_TAILNET
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    return state.enabled ? htonl(state.ip) : 0;
#else
    return 0;
#endif
}

static int listen_on(uint32_t ip)
{
    if (!ip) return -1;
    int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) return -1;
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = ip, .sin_port = htons(PORT) };
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) == 0 && listen(listener, 1) == 0)
        return listener;
    close(listener);
    return -1;
}

static int wait_for_computer(unsigned generation, int64_t deadline, uint32_t *via_vpn)
{
    if (!wifi_mgr_is_connected() || muse_passcode_locked()) return -1;
    uint32_t ip = station_ip(), vpn = tailnet_ip();
    int lan = listen_on(ip), tunnel = listen_on(vpn), fd = -1;
    int highest = lan > tunnel ? lan : tunnel;
    while (highest >= 0 && generation == s_generation && !muse_passcode_locked() && wifi_mgr_is_connected() &&
           station_ip() == ip && tailnet_ip() == vpn && (!deadline || esp_timer_get_time() < deadline)) {
        fd_set read;
        FD_ZERO(&read);
        if (lan >= 0) FD_SET(lan, &read);
        if (tunnel >= 0) FD_SET(tunnel, &read);
        struct timeval timeout = { .tv_sec = 1 };
        int ready = select(highest + 1, &read, NULL, NULL, &timeout);
        if (ready < 0) break;
        if (ready) {
            bool local = lan >= 0 && FD_ISSET(lan, &read);
            *via_vpn = local ? 0 : vpn;
            fd = accept(local ? lan : tunnel, NULL, NULL);
            break;
        }
    }
    if (lan >= 0) close(lan);
    if (tunnel >= 0) close(tunnel);
    return fd;
}

static void pair_computer(int fd, unsigned generation, const char *pin)
{
    uint8_t key[sizeof(s_key)];
    charm_pair_t result = charm_pair(fd, pin, key);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (generation == s_generation && !muse_passcode_locked()) {
        if (result == CHARM_PAIR_OK) {
            if (store_key(key)) {
                memcpy(s_key, key, sizeof(s_key));
                memset(s_pin, 0, sizeof(s_pin));
                s_deadline = 0;
            } else {
                stop();
                s_error = "Couldn't save the pairing.";
            }
        } else if (result == CHARM_PAIR_REFUSED && --s_tries == 0) {
            stop();
            s_error = "Wrong PIN. Tap Wireless Debugging for a new one.";
        }
    }
    xSemaphoreGive(s_lock);
    explicit_bzero(key, sizeof(key));
}

static void serve_computer(int fd, unsigned generation, const uint8_t *key, uint32_t vpn)
{
    static const int suites[] = { MBEDTLS_TLS_PSK_WITH_AES_128_GCM_SHA256, 0 };
    psk_hint_key_t psk = { .key = key, .key_size = sizeof(s_key), .hint = "amulet" };
    esp_tls_cfg_server_t cfg = { .psk_hint_key = &psk, .tls_version = ESP_TLS_VER_TLS_1_2,
                                 .ciphersuites_list = suites, .tls_handshake_timeout_ms = 5000 };
    esp_tls_t *tls = esp_tls_init();
    if (tls && esp_tls_server_session_create(&cfg, fd, tls) == 0) {
        size_t len;
        void *stale;
        while ((stale = xRingbufferReceive(s_out, &len, 0))) vRingbufferReturnItem(s_out, stale);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_connected = generation == s_generation && !muse_passcode_locked() && (!vpn || tailnet_ip() == vpn);
        xSemaphoreGive(s_lock);
        if (s_connected) session(tls, vpn);
        s_connected = false;
        s_generation++;
    }
    if (tls) esp_tls_server_session_delete(tls);
}

static void wireless_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_deadline && esp_timer_get_time() >= s_deadline) stop();
        if (!s_enabled) {
            s_running = false;
            xSemaphoreGive(s_lock);
            MUSE_TASK_END();
        }
        int64_t deadline = s_deadline;
        unsigned generation = s_generation;
        uint8_t key[sizeof(s_key)];
        char pin[sizeof(s_pin)];
        memcpy(key, s_key, sizeof(key));
        memcpy(pin, s_pin, sizeof(pin));
        xSemaphoreGive(s_lock);
        uint32_t vpn = 0;
        int fd = wait_for_computer(generation, deadline, &vpn);
        if (fd >= 0) {
            struct timeval limit = { .tv_sec = 5 };
            if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)) == 0 &&
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0) {
                if (deadline) pair_computer(fd, generation, pin);
                else serve_computer(fd, generation, key, vpn);
            }
            close(fd);
        }
        explicit_bzero(key, sizeof(key));
        explicit_bzero(pin, sizeof(pin));
        if (s_profile != DEBUGGING) {
            measure();
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void start(bool pair)
{
    static const log_tee_sink_t sink = { .line_bytes = 1024, .wanted = wanted, .line = log_line };
    if (!muse_settings_developer()) return;
    if (!s_out) s_out = xRingbufferCreateWithCaps(32 * 1024, RINGBUF_TYPE_BYTEBUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_out || !log_tee_add(&sink) ||
        (!s_running && muse_task_slot_run(&s_slot, wireless_task, "charm_wifi", 12288, NULL, 4,
                                          NULL, tskNO_AFFINITY) != pdPASS)) {
        s_error = "Low memory. Restart and try again.";
        return;
    }
    s_running = true;
    if (pair) {
        uint32_t n;
        if (!secure_random(&n, sizeof(n))) {
            s_error = "Connect to Wi-Fi and try again.";
            return;
        }
        snprintf(s_pin, sizeof(s_pin), "%06u", (unsigned)(n % 1000000));
        s_tries = PAIR_TRIES;
        s_deadline = esp_timer_get_time() + PAIR_US;
    }
    s_enabled = true;
    s_error = NULL;
}

void muse_wireless_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || !muse_settings_developer()) return;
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

void muse_wireless_note(char *out, size_t len, char pin[8])
{
    pin[0] = 0;
    if (!s_lock) {
        strlcpy(out, "Wireless debugging unavailable.", len);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_deadline) {
        struct in_addr addr = { .s_addr = station_ip() };
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &addr, ip, sizeof(ip));
        snprintf(out, len, "On your computer, run\namulet pair %s", ip);
        snprintf(pin, 8, "%.3s %.3s", s_pin, s_pin + 3);
    } else {
        strlcpy(out, s_error ? s_error : s_connected ? "Connected." : s_enabled ? "Waiting for computer." :
                "Connect to Wi-Fi. Pair only with a computer you trust to control this charm.", len);
    }
    xSemaphoreGive(s_lock);
}
