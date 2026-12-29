#include "muse_radio.h"

#include <stdatomic.h>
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

#include "muse_radio_mode.h"

/* The device's actions, and its job: the action under way. */
enum { STOP, START, SCAN, MONITOR, ACTIONS_N };
enum { NO_JOB = 0, STOPPING = ACTIONS_N };
enum { STACK = 4096, HOP_MS = 250, SCAN_MS = 120 /* a channel: beacons come every 102 ms */ };

static const char *TAG = "radio";
static atomic_int s_state = MUSE_RADIO_OFF;
static atomic_int s_job = NO_JOB;
static TaskHandle_t s_worker;
static SemaphoreHandle_t s_lock;   /* of s_nets */
static EXT_RAM_BSS_ATTR muse_radio_net_t s_nets[MUSE_RADIO_NETS];
static atomic_int s_net_count;
static atomic_uint s_frames[MUSE_RADIO_CHANNELS];

bool muse_radio_mode(void)
{
    return muse_restart_boot_was(MUSE_RESTART_RADIO);
}

/* ---- The device ---- */

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    muse_radio_channels_t channels;
    muse_radio_channels(&channels);
    values[0] = muse_radio_mode_state(atomic_load(&s_state));
    values[1] = atomic_load(&s_job);
    values[2] = atomic_load(&s_net_count);
    values[3] = channels.total;
    values[4] = channels.busiest;
    return 5;
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev, (void)params, (void)n, (void)text;
    int job = NO_JOB, monitoring = MONITOR;
    switch (action) {
    case STOP:
        atomic_compare_exchange_strong(&s_job, &monitoring, STOPPING);
        return 0;
    case START:
        return muse_radio_mode_start(atomic_load(&s_state), MUSE_RESTART_RADIO, NULL);
    case SCAN:
    case MONITOR:
        if (!atomic_compare_exchange_strong(&s_job, &job, action)) return job == action ? 0 : CAPABILITY_BUSY;
        if (atomic_load(&s_state) != MUSE_RADIO_RUNNING) {   /* the job before may just have failed */
            atomic_store(&s_job, NO_JOB);
            return -1;
        }
        xTaskNotifyGive(s_worker);
        return 0;
    default:
        return -1;
    }
}

static const capability_field_t FIELDS[] = {
    { "state", "", 0, MUSE_RADIO_STATES - 1 },
    { "job", "", 0, STOPPING },
    { "networks", "", 0, MUSE_RADIO_NETS },
    { "frames", "", 0, 0 },
    { "busiest", "", 0, MUSE_RADIO_CHANNELS },
};
static const capability_action_t ACTIONS[] = {
    [STOP] = { "stop", "Stops monitoring. A scan ends by itself.", NULL, 0, false },
    [START] = { "start", "Restarts the charm for the app that runs, without Wi-Fi, Bluetooth and Muse until it closes.", NULL, 0, false },
    [SCAN] = { "scan", "Listens for the Wi-Fi networks nearby, about 2 seconds.", NULL, 0, false },
    [MONITOR] = { "monitor", "Counts the Wi-Fi frames on each channel until stop.", NULL, 0, false },
};
static const capability_t DEVICE = {
    .name = MUSE_RADIO_DEVICE,
    .desc = "The 2.4 GHz radio, receive only. State: 0 off, 1 on, 2 the radio failed (start again), or what keeps it from starting: "
            "3 a call, 4 a timer, 5 music, 6 a voice note to send, 7 an update, 8 a recording. "
            "Job: 0 none, 2 scan, 3 monitor, 4 stopping. Busiest: the channel with the most frames.",
    .fields = FIELDS,
    .n_fields = sizeof(FIELDS) / sizeof(FIELDS[0]),
    .actions = ACTIONS,
    .n_actions = ACTIONS_N,
    .read = device_read,
    .call = device_call,
};

void muse_radio_register(void)
{
    capabilities_registry_register(&DEVICE);
}

int muse_radio_nets(muse_radio_net_t nets[MUSE_RADIO_NETS])
{
    if (atomic_load(&s_state) == MUSE_RADIO_OFF || !s_lock) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int count = atomic_load(&s_net_count);
    memcpy(nets, s_nets, count * sizeof(nets[0]));
    xSemaphoreGive(s_lock);
    return count;
}

void muse_radio_channels(muse_radio_channels_t *channels)
{
    uint32_t most = 0;
    *channels = (muse_radio_channels_t){ 0 };
    for (int i = 0; i < MUSE_RADIO_CHANNELS; i++) {
        uint32_t frames = channels->frames[i] = atomic_load(&s_frames[i]);
        channels->total += frames;
        if (frames > most) most = frames, channels->busiest = i + 1;
    }
}

/* ---- Listening ---- */

static bool wifi_start(void)
{
    const wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    const wifi_country_t all = { .cc = "01", .schan = 1, .nchan = MUSE_RADIO_CHANNELS, .policy = WIFI_COUNTRY_POLICY_MANUAL };   /* only to listen */
    esp_err_t err = esp_netif_init();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    return esp_wifi_init(&cfg) == ESP_OK && esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK && esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK &&
           esp_wifi_set_country(&all) == ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK && esp_wifi_start() == ESP_OK;
}

static void keep_net(const wifi_ap_record_t *ap)
{
    int count = atomic_load(&s_net_count), at = count;
    while (at > 0 && s_nets[at - 1].rssi < ap->rssi) at--;
    if (at == MUSE_RADIO_NETS) return;
    if (count < MUSE_RADIO_NETS) atomic_store(&s_net_count, ++count);
    memmove(&s_nets[at + 1], &s_nets[at], (count - at - 1) * sizeof(s_nets[0]));
    s_nets[at] = (muse_radio_net_t){ .channel = ap->primary, .auth = ap->authmode, .rssi = ap->rssi };
    memcpy(s_nets[at].bssid, ap->bssid, sizeof(s_nets[at].bssid));
    strlcpy(s_nets[at].ssid, (const char *)ap->ssid, sizeof(s_nets[at].ssid));
}

static bool scan(void)
{
    const wifi_scan_config_t passive = { .show_hidden = true, .scan_type = WIFI_SCAN_TYPE_PASSIVE, .scan_time.passive = SCAN_MS };
    uint16_t found = 0;
    bool scanned = esp_wifi_scan_start(&passive, true) == ESP_OK && esp_wifi_scan_get_ap_num(&found) == ESP_OK;
    wifi_ap_record_t ap;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    atomic_store(&s_net_count, 0);
    while (scanned && found--) {
        scanned = esp_wifi_scan_get_ap_record(&ap) == ESP_OK;
        if (scanned) keep_net(&ap);
    }
    if (!scanned) atomic_store(&s_net_count, 0);
    xSemaphoreGive(s_lock);
    return scanned;
}

static void count_frame(void *packet, wifi_promiscuous_pkt_type_t type)
{
    (void)type;
    unsigned channel = ((const wifi_promiscuous_pkt_t *)packet)->rx_ctrl.channel;
    if (channel >= 1 && channel <= MUSE_RADIO_CHANNELS) atomic_fetch_add(&s_frames[channel - 1], 1);
}

static bool monitor(void)
{
    const wifi_promiscuous_filter_t all = { .filter_mask = WIFI_PROMIS_FILTER_MASK_ALL };
    for (int i = 0; i < MUSE_RADIO_CHANNELS; i++) atomic_store(&s_frames[i], 0);
    bool hears = esp_wifi_set_promiscuous_rx_cb(count_frame) == ESP_OK && esp_wifi_set_promiscuous_filter(&all) == ESP_OK &&
                 esp_wifi_set_promiscuous(true) == ESP_OK;
    for (int i = 0; hears && atomic_load(&s_job) == MONITOR; i = (i + 1) % MUSE_RADIO_CHANNELS) {
        hears = esp_wifi_set_channel(i + 1, WIFI_SECOND_CHAN_NONE) == ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(HOP_MS));
    }
    return esp_wifi_set_promiscuous(false) == ESP_OK && hears;
}

static void work(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!(atomic_load(&s_job) == SCAN ? scan() : monitor())) {
            ESP_LOGE(TAG, "the radio failed");
            atomic_store(&s_state, MUSE_RADIO_FAILED);
        }
        atomic_store(&s_job, NO_JOB);
    }
}

void muse_radio_listen(void)
{
    s_lock = xSemaphoreCreateMutex();
    bool works = s_lock && wifi_start() && xTaskCreate(work, TAG, STACK, NULL, 4, &s_worker) == pdPASS;
    if (!works) ESP_LOGE(TAG, "the radio didn't start");
    atomic_store(&s_state, works ? MUSE_RADIO_RUNNING : MUSE_RADIO_FAILED);
}
