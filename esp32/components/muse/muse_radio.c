#include "muse_radio.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "capabilities_registry.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "muse_keep.h"
#include "muse_music.h"
#include "muse_passcode.h"
#include "muse_restart.h"
#include "muse_voice.h"

/* The device's state, as the app has it. */
enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING, STATES };
/* Jobs and actions share their numbers. Stop is action 0 only. */
enum { JOB_NONE, JOB_SCAN = MUSE_RADIO_ACT_SCAN, JOB_MONITOR };
enum { STACK = 8192, RX_HOP_MS = 250 };

static const char *TAG = "radio";
static atomic_int s_state = OFF;
static atomic_bool s_leaving;
static atomic_bool s_stop;
static atomic_int s_job = JOB_NONE;
static volatile uint32_t s_count, s_names;
static volatile uint8_t s_channel;
static volatile uint8_t s_rx_channel = 1;
static uint32_t s_chan[MUSE_RADIO_CHANNELS];
/* Guards the job, so a reader never sees a new job with old counters.
 * Counters and the channel are atomics of their own and are read outside it. */
static portMUX_TYPE s_job_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_lock;   /* of s_nets */
static TaskHandle_t s_worker;
static int s_net_count;
static muse_radio_net_t s_nets[MUSE_RADIO_NETS];

/* RTC memory outlasts the restart, and only the boot into the mode reads it: the start that just
 * wrote it. The magic stays set so the run loop can read the app id from it too. */
static RTC_NOINIT_ATTR struct { uint32_t magic; int count; muse_radio_net_t nets[MUSE_RADIO_NETS]; char app[32]; } s_saved;
#define SAVED_MAGIC 0x52414449u   /* "RADI" */

bool muse_radio_mode(void)
{
    return muse_restart_boot_was(MUSE_RESTART_RADIO);
}

const char *muse_radio_app_id(void)
{
    return s_saved.magic == SAVED_MAGIC && s_saved.app[0] ? s_saved.app : MUSE_RADIO_APP;
}

/* ---- The device ---- */

/* What would keep a restart from starting, whatever the last result was.
 * A failed start must not hide a call, timer, music, voice note or update. */
static int blockers(void)
{
    muse_keep_t time;
    if (muse_voice_in_call()) return IN_CALL;
    if (muse_keep_first(&time)) return TIMER_RUNS;
    if (muse_music_playing()) return MUSIC_PLAYS;
    if (muse_voice_notes_saved()) return NOTE_WAITS;
    return muse_radio_updating() ? UPDATING : OFF;
}

/* What the restart would cut short, or the last result. */
static int state(void)
{
    if (atomic_load(&s_state) == RUNNING) return RUNNING;
    int blocked = blockers();
    if (blocked != OFF) return blocked;
    return atomic_load(&s_state) == FAILED ? FAILED : OFF;
}

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    int st = state();
    int job;
    portENTER_CRITICAL(&s_job_mux);
    job = atomic_load(&s_job);
    portEXIT_CRITICAL(&s_job_mux);
    values[0] = (float)st;
    values[1] = (float)job;
    values[2] = (float)__atomic_load_n(&s_count, __ATOMIC_RELAXED);
    values[3] = (float)__atomic_load_n(&s_names, __ATOMIC_RELAXED);
    values[4] = (float)__atomic_load_n(&s_channel, __ATOMIC_RELAXED);
    return 5;
}

static bool can_start(void)
{
    int now = atomic_load(&s_state);
    return (now == OFF || now == FAILED) && blockers() == OFF;
}

/* Strongest first; a network seen twice keeps the stronger reading. */
static void insert_net(muse_radio_net_t *list, int *count, const muse_radio_net_t *net)
{
    for (int i = 0; i < *count; i++) {
        if (!memcmp(list[i].bssid, net->bssid, 6)) {
            if (net->rssi > list[i].rssi) list[i].rssi = net->rssi;
            return;
        }
    }
    int at = *count;
    while (at > 0 && list[at - 1].rssi < net->rssi) at--;
    if (at == MUSE_RADIO_NETS) return;
    if (*count < MUSE_RADIO_NETS) (*count)++;
    memmove(&list[at + 1], &list[at], (*count - at - 1) * sizeof list[0]);
    list[at] = *net;
}

static void keep_net(int8_t rssi, uint8_t channel, uint8_t auth, const uint8_t bssid[6], const char *ssid)
{
    muse_radio_net_t net = { .rssi = rssi, .channel = channel, .auth = auth };
    memcpy(net.bssid, bssid, 6);
    strlcpy(net.ssid, ssid ? ssid : "", sizeof net.ssid);
    insert_net(s_saved.nets, &s_saved.count, &net);
}

static void save_net(const muse_radio_net_t *net)
{
    keep_net(net->rssi, net->channel, net->auth, net->bssid, net->ssid);
}

/* The networks' names, while there is Wi-Fi: a failed scan stops here instead of restarting with none.
 * The app id is taken before the scan, and checked again after it, so switching apps during the
 * scan cannot restart into the app that was opened last. The scan takes seconds, in which a call
 * can begin or the app close, so the start checks run again after it too. */
static void leave(void *arg)
{
    (void)arg;
    s_saved.magic = 0;
    s_saved.count = 0;
    muse_radio_running_id(s_saved.app, sizeof s_saved.app);
    bool scanned = muse_radio_scan(save_net);
    if (!scanned) {
        /* No saved list and no restart: the app sees FAILED and offers Try Again, instead of
         * entering radio mode with no networks and no way back except closing the app. */
        s_saved.count = 0;
        ESP_LOGE(TAG, "Wi-Fi scan before radio mode failed; not restarting");
        atomic_store(&s_state, FAILED);
        atomic_store(&s_leaving, false);
        vTaskDelete(NULL);
    }
    s_saved.magic = SAVED_MAGIC;
    if (can_start() && muse_radio_app_open()) muse_restart_soon(MUSE_RESTART_RADIO);
    else atomic_store(&s_leaving, false);
    vTaskDelete(NULL);
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev, (void)params, (void)n, (void)text;
    if (action == MUSE_RADIO_ACT_STOP) {
        atomic_store(&s_stop, true);
        return 0;
    }
    int st = state();
    if (action == MUSE_RADIO_ACT_START && st != RUNNING) {
        if (!can_start()) return CAPABILITY_BUSY;
        if (muse_passcode_guest_blocks()) return CAPABILITY_BUSY;   /* the restart would end Guest Mode */
        if (atomic_exchange(&s_leaving, true)) return 0;
        if (xTaskCreate(leave, TAG, STACK, NULL, 1, NULL) == pdPASS) return 0;
        atomic_store(&s_leaving, false);
        return CAPABILITY_BUSY;
    }
    if (st != RUNNING) return st == FAILED ? -1 : CAPABILITY_BUSY;
    if (action < MUSE_RADIO_ACT_SCAN || action > MUSE_RADIO_ACT_MONITOR) return -1;
    /* Any other job running means busy. */
    portENTER_CRITICAL(&s_job_mux);
    int job = atomic_load(&s_job);
    bool start = job == JOB_NONE;
    if (!start && job != action) {
        portEXIT_CRITICAL(&s_job_mux);
        return CAPABILITY_BUSY;
    }
    atomic_store(&s_job, action);
    if (start) {
        __atomic_store_n(&s_count, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&s_names, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&s_channel, 0, __ATOMIC_RELAXED);
        atomic_store(&s_stop, false);
    }
    portEXIT_CRITICAL(&s_job_mux);
    if (start && s_worker) xTaskNotifyGive(s_worker);
    return 0;
}

static const capability_field_t FIELDS[] = {
    { "state", "", 0, STATES - 1 },
    { "job", "", 0, JOB_MONITOR },
    { "count", "", 0, 0 },
    { "names", "", 0, 0 },
    { "channel", "", 0, MUSE_RADIO_CHANNELS },
};
static const capability_action_t ACTIONS[] = {
    { "stop", "Stops the current radio job.", NULL, 0, false },
    { "start", "Scans nearby Wi-Fi, then restarts the charm for radio diagnostics. Muse, Wi-Fi and Bluetooth pause until the app closes.", NULL, 0, false },
    { "scan", "Scans nearby Wi-Fi networks again.", NULL, 0, false },
    { "monitor", "Counts Wi-Fi frames on each 2.4 GHz channel.", NULL, 0, false },
};
static const capability_t DEVICE = {
    .name = MUSE_RADIO_APP,
    .desc = "The 2.4 GHz radio, for diagnostics. State: 0 ready to open radio mode, 1 in radio mode, 2 the radio failed, "
            "or what keeps it from starting: 3 a call, 4 a timer, 5 music, 6 a voice note to send, 7 an update.",
    .fields = FIELDS,
    .n_fields = 5,
    .actions = ACTIONS,
    .n_actions = 4,
    .read = device_read,
    .call = device_call,
};

void muse_radio_register(void)
{
    capabilities_registry_register(&DEVICE);
}

/* ---- Radio ---- */

static bool wifi_start(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    if (!esp_netif_create_default_wifi_sta()) return false;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = false;
    if (esp_wifi_init(&cfg) != ESP_OK) return false;
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK) return false;
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return false;
    wifi_country_t country = {
        .cc = "US", .schan = 1, .nchan = 13,
        .policy = WIFI_COUNTRY_POLICY_MANUAL,
    };
    if (esp_wifi_set_country(&country) != ESP_OK) return false;
    if (esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK) return false;
    if (esp_wifi_start() != ESP_OK) return false;
    return true;
}

static int scan_now(muse_radio_net_t *out)
{
    memset(out, 0, sizeof(*out) * MUSE_RADIO_NETS);
    int count = 0;
    esp_wifi_set_promiscuous(false);
    wifi_scan_config_t scan = { .show_hidden = true, .scan_type = WIFI_SCAN_TYPE_ACTIVE, .scan_time.active = { .min = 20, .max = 40 } };
    if (esp_wifi_scan_start(&scan, true) != ESP_OK) return -1;
    wifi_ap_record_t ap;
    while (esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {
        muse_radio_net_t net = { .rssi = ap.rssi, .channel = ap.primary, .auth = ap.authmode };
        memcpy(net.bssid, ap.bssid, 6);
        strlcpy(net.ssid, (const char *)ap.ssid, sizeof net.ssid);
        insert_net(out, &count, &net);
    }
    muse_radio_sort_nets(out, count);
    return count;
}

static void rx_frame(void *buf, wifi_promiscuous_pkt_type_t type)
{
    (void)buf, (void)type;
    unsigned ch = __atomic_load_n(&s_rx_channel, __ATOMIC_RELAXED);
    if (ch >= 1 && ch <= MUSE_RADIO_CHANNELS) __atomic_fetch_add(&s_chan[ch - 1], 1, __ATOMIC_RELAXED);
}

static void monitor(void)
{
    memset(s_chan, 0, sizeof s_chan);
    esp_wifi_set_promiscuous_rx_cb(rx_frame);
    esp_wifi_set_promiscuous_filter(&(wifi_promiscuous_filter_t){ .filter_mask = WIFI_PROMIS_FILTER_MASK_ALL });
    esp_wifi_set_promiscuous(true);
    while (!atomic_load(&s_stop)) {
        for (int ch = 1; ch <= MUSE_RADIO_CHANNELS && !atomic_load(&s_stop); ch++) {
            __atomic_store_n(&s_rx_channel, (uint8_t)ch, __ATOMIC_RELAXED);
            esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
            uint32_t busiest = 0;
            uint8_t at = 0;
            for (int i = 0; i < MUSE_RADIO_CHANNELS; i++) {
                uint32_t c = __atomic_load_n(&s_chan[i], __ATOMIC_RELAXED);
                if (c > busiest) { busiest = c; at = (uint8_t)(i + 1); }
            }
            __atomic_store_n(&s_channel, at, __ATOMIC_RELAXED);
            uint32_t total = 0;
            for (int i = 0; i < MUSE_RADIO_CHANNELS; i++) total += s_chan[i];
            __atomic_store_n(&s_count, total, __ATOMIC_RELAXED);
            vTaskDelay(pdMS_TO_TICKS(RX_HOP_MS));
        }
    }
    esp_wifi_set_promiscuous(false);
}

/* One rescan in radio mode. A failed rescan clears the list, so the app never
 * shows stale networks as fresh, and reports FAILED, so it can offer Try Again. */
static void rescan(void)
{
    muse_radio_net_t *fresh = malloc(sizeof(*fresh) * MUSE_RADIO_NETS);
    if (!fresh) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        memset(s_nets, 0, sizeof s_nets);
        s_net_count = 0;
        __atomic_store_n(&s_names, 0, __ATOMIC_RELAXED);
        xSemaphoreGive(s_lock);
        atomic_store(&s_state, FAILED);
        ESP_LOGE(TAG, "rescan had no memory; the network list is cleared");
        return;
    }
    int n = scan_now(fresh);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (n >= 0) {
        memcpy(s_nets, fresh, sizeof s_nets);
        s_net_count = n;
        __atomic_store_n(&s_names, (uint32_t)n, __ATOMIC_RELAXED);
    } else {
        memset(s_nets, 0, sizeof s_nets);
        s_net_count = 0;
        __atomic_store_n(&s_names, 0, __ATOMIC_RELAXED);
        atomic_store(&s_state, FAILED);
        ESP_LOGE(TAG, "rescan failed; the network list is cleared");
    }
    xSemaphoreGive(s_lock);
    free(fresh);
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int job;
        portENTER_CRITICAL(&s_job_mux);
        job = atomic_load(&s_job);
        portEXIT_CRITICAL(&s_job_mux);
        if (job == JOB_NONE) continue;
        switch (job) {
        case JOB_SCAN: rescan(); break;
        case JOB_MONITOR: monitor(); break;
        default: break;
        }
        portENTER_CRITICAL(&s_job_mux);
        if (atomic_load(&s_job) == job) atomic_store(&s_job, JOB_NONE);
        portEXIT_CRITICAL(&s_job_mux);
    }
}

static bool valid_saved_net(const muse_radio_net_t *net)
{
    if (net->channel < 1 || net->channel > MUSE_RADIO_CHANNELS) return false;
    if (net->ssid[sizeof(net->ssid) - 1] != 0) return false;
    if (net->auth >= WIFI_AUTH_MAX) return false;
    if (net->rssi > 0 || net->rssi < -120) return false;
    bool zero = true, ones = true;
    for (int i = 0; i < 6; i++) {
        if (net->bssid[i]) zero = false;
        if (net->bssid[i] != 0xff) ones = false;
    }
    return !zero && !ones;
}

void muse_radio_listen(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_net_count = 0;
    if (s_saved.magic == SAVED_MAGIC && s_saved.count >= 0 && s_saved.count <= MUSE_RADIO_NETS) {
        int n = 0;
        for (int i = 0; i < s_saved.count; i++) {
            if (!valid_saved_net(&s_saved.nets[i])) continue;
            s_nets[n++] = s_saved.nets[i];
        }
        s_net_count = n;
        muse_radio_sort_nets(s_nets, n);
        __atomic_store_n(&s_names, (uint32_t)n, __ATOMIC_RELAXED);
    }
    if (!s_lock || !wifi_start()) {
        atomic_store(&s_state, FAILED);
        ESP_LOGE(TAG, "Wi-Fi did not start");
        return;
    }
    if (xTaskCreate(worker, TAG, STACK, NULL, 4, &s_worker) != pdPASS) {
        atomic_store(&s_state, FAILED);
        return;
    }
    atomic_store(&s_state, RUNNING);
}

int muse_radio_nets(muse_radio_net_t *out, int max)
{
    if (!s_lock || !out || max <= 0) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = s_net_count < max ? s_net_count : max;
    if (n > 0) memcpy(out, s_nets, (size_t)n * sizeof out[0]);
    xSemaphoreGive(s_lock);
    return n;
}

int muse_radio_channels(muse_radio_channels_t *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    uint32_t busiest = 0;
    for (int i = 0; i < MUSE_RADIO_CHANNELS; i++) {
        out->channel[i] = __atomic_load_n(&s_chan[i], __ATOMIC_RELAXED);
        out->packets += out->channel[i];
        if (out->channel[i] > busiest) { busiest = out->channel[i]; out->busiest = (uint8_t)(i + 1); }
    }
    return (int)sizeof *out;
}
