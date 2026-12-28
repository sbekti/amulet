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
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"

#include "muse_keep.h"
#include "muse_music.h"
#include "muse_passcode.h"
#include "muse_restart.h"
#include "muse_voice.h"

/* The device's state, as the app has it. */
enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING, STATES };
/* Jobs and actions share their numbers. Stop is action 0 only. */
enum { JOB_NONE, JOB_SCAN = MUSE_RADIO_ACT_SCAN, JOB_MONITOR, JOB_TRANSMIT, JOB_ADVERTISE };
enum { BLE_OFF, BLE_STARTING, BLE_READY, BLE_FAILED };
enum { STACK = 8192, BLE_WAIT_MS = 2000, RX_HOP_MS = 250, BLE_STEP_LOG = 50, BLE_FAIL_MAX = 100,
       FRAME_MAX = 2048, ADV_MAX = 31 };

static const char *TAG = "radio";
static atomic_int s_state = OFF;
static atomic_bool s_leaving;
static atomic_bool s_stop;
static atomic_int s_job = JOB_NONE;
static atomic_int s_target;
static volatile uint32_t s_count, s_names;
static volatile uint8_t s_channel;
static volatile uint8_t s_rx_channel = 1;
static uint32_t s_chan[MUSE_RADIO_CHANNELS];
/* Guards the job+target pair, so a reader never sees a new job with the old target. Counters and the
 * channel are atomics of their own and are read outside it. The frame and payload are written under
 * it too, when a job starts, and only read by the worker's job. */
static portMUX_TYPE s_job_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_lock;   /* of s_nets */
static TaskHandle_t s_worker;
static atomic_int s_ble = BLE_OFF;
static atomic_bool s_ble_synced;
static int s_net_count;
static muse_radio_net_t s_nets[MUSE_RADIO_NETS];
static uint8_t s_frame[FRAME_MAX];
static size_t s_frame_len;
static uint32_t s_tx_count, s_tx_interval_ms;
static volatile uint32_t s_tx_version, s_adv_version;   /* bumped when the frame or payload changes */
static uint8_t s_adv[ADV_MAX];
static size_t s_adv_len;
static uint32_t s_adv_interval_ms;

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

/* What the restart would cut short. */
static int state(void)
{
    muse_keep_t time;
    int now = atomic_load(&s_state);
    if (now != OFF) return now;
    if (muse_voice_in_call()) return IN_CALL;
    if (muse_keep_first(&time)) return TIMER_RUNS;
    if (muse_music_playing()) return MUSIC_PLAYS;
    if (muse_voice_notes_saved()) return NOTE_WAITS;
    return muse_radio_updating() ? UPDATING : OFF;
}

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    /* state() takes the keep lock, so it runs before the spinlock, never under it. */
    int st = state();
    int job, target;
    portENTER_CRITICAL(&s_job_mux);
    job = atomic_load(&s_job);
    target = atomic_load(&s_target);
    portEXIT_CRITICAL(&s_job_mux);
    values[0] = (float)st;
    values[1] = (float)job;
    values[2] = (float)__atomic_load_n(&s_count, __ATOMIC_RELAXED);
    values[3] = (float)__atomic_load_n(&s_names, __ATOMIC_RELAXED);
    values[4] = (float)target;
    values[5] = (float)__atomic_load_n(&s_channel, __ATOMIC_RELAXED);
    return 6;
}

static bool can_start(void)
{
    int now = state();
    return now == OFF || now == FAILED;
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
 * The scan takes seconds, in which a call can begin or the app close. */
static void leave(void *arg)
{
    (void)arg;
    s_saved.magic = 0;
    s_saved.count = 0;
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
    muse_radio_running_id(s_saved.app, sizeof s_saved.app);
    if (can_start() && muse_radio_app_open()) muse_restart_soon(MUSE_RESTART_RADIO);
    else atomic_store(&s_leaving, false);
    vTaskDelete(NULL);
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev;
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
    if (action < MUSE_RADIO_ACT_SCAN || action > MUSE_RADIO_ACT_ADVERTISE) return -1;
    /* Decode the job's bytes first, so a busy device is left alone. */
    uint8_t bytes[FRAME_MAX];
    size_t bytes_len = 0;
    int target = 0;
    uint32_t count = 0, interval_ms = 0;
    if (action == MUSE_RADIO_ACT_TRANSMIT) {
        if (n < 3 || !text) return -1;
        int channel = (int)params[0];
        if (channel < 1 || channel > MUSE_RADIO_CHANNELS || params[1] < 0 || params[2] < 1) return -1;
        int len = muse_radio_hex_decode(text, bytes, sizeof bytes);
        if (len <= 0) return -1;
        bytes_len = (size_t)len;
        target = channel;
        count = (uint32_t)params[1];
        interval_ms = (uint32_t)params[2];
    } else if (action == MUSE_RADIO_ACT_ADVERTISE) {
        if (n < 1 || !text || atomic_load(&s_ble) != BLE_READY) return -1;
        if (params[0] < 20) return -1;
        int len = muse_radio_hex_decode(text, bytes, ADV_MAX);
        if (len <= 0) return -1;
        bytes_len = (size_t)len;
        interval_ms = (uint32_t)params[0];
    }
    /* A transmit or advertise call while its job runs changes what the job sends; the count keeps
     * going. Any other job running means busy. */
    portENTER_CRITICAL(&s_job_mux);
    int job = atomic_load(&s_job);
    bool start = job == JOB_NONE;
    if (!start && job != action) {
        portEXIT_CRITICAL(&s_job_mux);
        return CAPABILITY_BUSY;
    }
    atomic_store(&s_job, action);
    atomic_store(&s_target, target);
    if (action == MUSE_RADIO_ACT_TRANSMIT) {
        memcpy(s_frame, bytes, bytes_len);
        s_frame_len = bytes_len;
        s_tx_count = count;
        s_tx_interval_ms = interval_ms;
        s_tx_version++;
    } else if (action == MUSE_RADIO_ACT_ADVERTISE) {
        memcpy(s_adv, bytes, bytes_len);
        s_adv_len = bytes_len;
        s_adv_interval_ms = interval_ms;
        s_adv_version++;
    }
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
    { "job", "", 0, JOB_ADVERTISE },
    { "count", "", 0, 0 },
    { "names", "", 0, 0 },
    { "target", "", 0, MUSE_RADIO_NETS },
    { "channel", "", 0, MUSE_RADIO_CHANNELS },
};
static const capability_action_t ACTIONS[] = {
    { "stop", "Stops the current radio job.", NULL, 0, false },
    { "start", "Scans nearby Wi-Fi, then restarts the charm for radio diagnostics. Muse, Wi-Fi and Bluetooth pause until the app closes.", NULL, 0, false },
    { "scan", "Scans nearby Wi-Fi networks again.", NULL, 0, false },
    { "monitor", "Counts Wi-Fi frames on each 2.4 GHz channel.", NULL, 0, false },
    { "transmit", "Transmits one raw frame, as hex text: channel, count (0: until stopped), interval in ms. A call while it runs changes the frame.", (const capability_field_t[]){{"channel", "", 1, MUSE_RADIO_CHANNELS}, {"count", "", 0, 100000}, {"interval_ms", "", 1, 5000}}, 3, true },
    { "advertise", "Advertises one BLE payload, as hex text, every interval in ms. A call while it runs changes the payload.", (const capability_field_t[]){{"interval_ms", "", 20, 5000}}, 1, true },
};
static const capability_t DEVICE = {
    .name = MUSE_RADIO_APP,
    .desc = "The 2.4 GHz radio, for diagnostics. State: 0 ready to open radio mode, 1 in radio mode, 2 the radio failed, "
            "or what keeps it from starting: 3 a call, 4 a timer, 5 music, 6 a voice note to send, 7 an update.",
    .fields = FIELDS,
    .n_fields = 6,
    .actions = ACTIONS,
    .n_actions = 6,
    .read = device_read,
    .call = device_call,
};

void muse_radio_register(void)
{
    capabilities_registry_register(&DEVICE);
}

/* ---- Radio ---- */

/* Raw frame transmit needs the frames out, past the prebuilt net80211 check. */
int __wrap_ieee80211_raw_frame_sanity_check(int32_t arg, int32_t arg2, int32_t arg3)
{
    (void)arg, (void)arg2, (void)arg3;
    return 1;
}

static void on_sync(void)
{
    atomic_store(&s_ble_synced, true);
}

static void on_reset(int reason)
{
    (void)reason;
    atomic_store(&s_ble_synced, false);
    if (atomic_load(&s_ble) == BLE_READY) atomic_store(&s_ble, BLE_FAILED);
}

static void ble_host(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static int adv_event(struct ble_gap_event *event, void *arg)
{
    (void)event, (void)arg;
    return 0;
}

static void ble_init(void)
{
    if (atomic_load(&s_ble) != BLE_OFF) return;
    atomic_store(&s_ble, BLE_STARTING);
    if (nimble_port_init() != ESP_OK) {
        atomic_store(&s_ble, BLE_FAILED);
        ESP_LOGW(TAG, "BLE host did not start");
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(ble_host);
    for (int i = 0; i < BLE_WAIT_MS / 20 && !atomic_load(&s_ble_synced); i++) vTaskDelay(pdMS_TO_TICKS(20));
    atomic_store(&s_ble, atomic_load(&s_ble_synced) ? BLE_READY : BLE_FAILED);
    if (atomic_load(&s_ble) != BLE_READY) ESP_LOGW(TAG, "BLE host did not come up");
}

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

static void tx(const uint8_t *frame, size_t len)
{
    if (esp_wifi_80211_tx(WIFI_IF_STA, frame, len, true) == ESP_OK) __atomic_fetch_add(&s_count, 1, __ATOMIC_RELAXED);
}

static void rx_frame(void *buf, wifi_promiscuous_pkt_type_t type)
{
    (void)buf, (void)type;
    unsigned ch = __atomic_load_n(&s_rx_channel, __ATOMIC_RELAXED);
    if (ch >= 1 && ch <= MUSE_RADIO_CHANNELS) __atomic_fetch_add(&s_chan[ch - 1], 1, __ATOMIC_RELAXED);
}

static void transmit(void)
{
    /* A local copy, so a call that changes the frame mid-job cannot tear a send. A new frame
     * restarts the count: the count is per frame, not per job. */
    uint8_t frame[FRAME_MAX];
    size_t len = 0;
    int channel = 0, applied = 0;
    uint32_t count = 0, interval_ms = 0, version = 0, sent = 0;
    while (!atomic_load(&s_stop)) {
        portENTER_CRITICAL(&s_job_mux);
        if (s_tx_version != version) {
            memcpy(frame, s_frame, s_frame_len);
            len = s_frame_len;
            channel = atomic_load(&s_target);
            count = s_tx_count;
            interval_ms = s_tx_interval_ms;
            version = s_tx_version;
            sent = 0;
        }
        portEXIT_CRITICAL(&s_job_mux);
        if (!len || !channel) break;
        if (channel != applied) {
            esp_wifi_set_promiscuous(false);
            esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
            __atomic_store_n(&s_channel, (uint8_t)channel, __ATOMIC_RELAXED);
            applied = channel;
        }
        tx(frame, len);
        if (++sent >= count && count != 0) break;
        vTaskDelay(pdMS_TO_TICKS(interval_ms));
    }
}

static bool advertise(void)
{
    if (atomic_load(&s_ble) != BLE_READY) return false;
    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_NON;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    params.itvl_min = BLE_GAP_ADV_ITVL_MS(20);
    params.itvl_max = BLE_GAP_ADV_ITVL_MS(30);
    uint8_t payload[ADV_MAX];
    size_t len = 0;
    uint32_t interval_ms = 0, version = 0;
    int failures = 0;
    while (!atomic_load(&s_stop)) {
        if (atomic_load(&s_ble) != BLE_READY) return false;
        portENTER_CRITICAL(&s_job_mux);
        if (s_adv_version != version) {
            memcpy(payload, s_adv, s_adv_len);
            len = s_adv_len;
            interval_ms = s_adv_interval_ms;
            version = s_adv_version;
        }
        portEXIT_CRITICAL(&s_job_mux);
        if (!len) break;
        int rc = ble_gap_adv_stop();
        if (rc == 0 || rc == BLE_HS_EALREADY) rc = 0;
        ble_addr_t addr;
        if (rc == 0) rc = ble_hs_id_gen_rnd(0, &addr);
        if (rc == 0) rc = ble_hs_id_set_rnd(addr.val);
        if (rc == 0) rc = ble_gap_adv_set_data(payload, len);
        if (rc == 0) rc = ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, NULL, BLE_HS_FOREVER, &params, adv_event, NULL);
        if (rc == 0) {
            __atomic_fetch_add(&s_count, 1, __ATOMIC_RELAXED);
            failures = 0;
        } else if (++failures == 1 || failures % BLE_STEP_LOG == 0) {
            ESP_LOGW(TAG, "BLE advertise failed rc=%d (%d in a row)", rc, failures);
        }
        if (failures >= BLE_FAIL_MAX) return false;
        vTaskDelay(pdMS_TO_TICKS(interval_ms));
    }
    int rc = ble_gap_adv_stop();
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "BLE advertise stop failed rc=%d", rc);
    return true;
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
        bool failed = false;
        switch (job) {
        case JOB_SCAN: {
            muse_radio_net_t *fresh = malloc(sizeof(*fresh) * MUSE_RADIO_NETS);
            if (fresh) {
                int n = scan_now(fresh);
                xSemaphoreTake(s_lock, portMAX_DELAY);
                if (n >= 0) {
                    memcpy(s_nets, fresh, sizeof s_nets);
                    s_net_count = n;
                    __atomic_store_n(&s_names, (uint32_t)n, __ATOMIC_RELAXED);
                }
                xSemaphoreGive(s_lock);
                free(fresh);
            }
            break;
        }
        case JOB_MONITOR: monitor(); break;
        case JOB_TRANSMIT: transmit(); break;
        case JOB_ADVERTISE: failed = !advertise(); break;
        default: break;
        }
        portENTER_CRITICAL(&s_job_mux);
        if (failed) atomic_store(&s_state, FAILED);
        if (atomic_load(&s_job) == job) atomic_store(&s_job, JOB_NONE);
        portEXIT_CRITICAL(&s_job_mux);
        if (failed) ESP_LOGW(TAG, "the BLE job stopped: the host is not ready");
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
    ble_init();
    if (atomic_load(&s_ble) != BLE_READY) {
        atomic_store(&s_state, FAILED);
        ESP_LOGE(TAG, "BLE did not start");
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
