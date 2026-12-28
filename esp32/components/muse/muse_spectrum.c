#include "muse_spectrum.h"

#include <string.h>

#include "capabilities_registry.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "muse_mem.h"
#include "muse_radio_mode.h"
#include "muse_spectrum_radio.h"

enum { FAILED_CAPTURES = 100, LOGGED_CAPTURES = 1000, STACK = 8192 };

static const char *TAG = "spectrum";
static volatile int s_state = MUSE_RADIO_OFF;
static SemaphoreHandle_t s_lock;   /* of s_heard */
static muse_spectrum_t *s_heard;
static uint16_t (*s_density)[MUSE_SPECTRUM_LEVELS];
/* RTC memory outlasts the restart, and only one into the mode reads it: that has just written it. */
static RTC_NOINIT_ATTR struct { int count; muse_spectrum_ssid_t list[MUSE_SPECTRUM_SSIDS]; } s_ssids;

bool muse_spectrum_mode(void)
{
    return muse_restart_boot_was(MUSE_RESTART_SPECTRUM);
}

/* ---- The device ---- */

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    values[0] = muse_radio_mode_state(s_state);
    return 1;
}

static void keep_ssid(int8_t rssi, uint8_t channel, const char *ssid)
{
    int at = s_ssids.count;
    while (at > 0 && s_ssids.list[at - 1].rssi < rssi) at--;
    if (at == MUSE_SPECTRUM_SSIDS) return;
    if (s_ssids.count < MUSE_SPECTRUM_SSIDS) s_ssids.count++;
    memmove(&s_ssids.list[at + 1], &s_ssids.list[at], (s_ssids.count - at - 1) * sizeof(s_ssids.list[0]));
    s_ssids.list[at] = (muse_spectrum_ssid_t){ .rssi = rssi, .channel = channel };
    strlcpy(s_ssids.list[at].name, ssid, sizeof(s_ssids.list[at].name));
}

/* The networks' names, while there is Wi-Fi. Without any, the restart goes on. */
static void prepare(void)
{
    s_ssids.count = 0;
    muse_spectrum_scan(keep_ssid);
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev, (void)params, (void)n, (void)text;
    return action == 0 ? muse_radio_mode_start(s_state, MUSE_RESTART_SPECTRUM, prepare) : -1;
}

static const capability_field_t FIELDS[] = { { "state", "", 0, MUSE_RADIO_STATES - 1 } };
static const capability_action_t ACTIONS[] = {
    { "start", "Restarts the charm to listen, without Wi-Fi, Bluetooth and Muse until the Spectrum app closes.", NULL, 0, false },
};
static const capability_t DEVICE = {
    .name = MUSE_SPECTRUM_APP,
    .desc = "The 2.4 GHz band, for the Spectrum app. State: 0 off, 1 listening, 2 the radio failed, or what keeps it from starting: "
            "3 a call, 4 a timer, 5 music, 6 a voice note to send, 7 an update, 8 a recording.",
    .fields = FIELDS,
    .n_fields = 1,
    .actions = ACTIONS,
    .n_actions = 1,
    .read = device_read,
    .call = device_call,
};

void muse_spectrum_register(void)
{
    capabilities_registry_register(&DEVICE);
}

/* ---- Listening ---- */

static bool hear(void)
{
    const uint32_t *samples = muse_spectrum_radio_capture();
    muse_spectrum_snapshot_t heard;
    if (!samples || !muse_spectrum_hear(s_heard, samples, MUSE_SPECTRUM_SAMPLES, &heard)) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);   /* only now: the app doesn't wait for the maths */
    muse_spectrum_add(s_heard, &heard);
    xSemaphoreGive(s_lock);
    return true;
}

static void listen(void *arg)
{
    (void)arg;
    int count = 0, missed = 0;
    int64_t busy_us = 0;
    for (int failed = 0; failed < FAILED_CAPTURES;) {
        int64_t from = esp_timer_get_time();
        failed = hear() ? 0 : failed + 1;
        busy_us += esp_timer_get_time() - from;
        missed += failed > 0;
        if (++count == LOGGED_CAPTURES) {
            ESP_LOGI(TAG, "%d snapshots, %d missed, %d us each, noise %d, stack %u free", count, missed, (int)(busy_us / count),
                     (int)s_heard->noise, (unsigned)uxTaskGetStackHighWaterMark(NULL));
            count = missed = busy_us = 0;
        }
        vTaskDelay(1);
    }
    ESP_LOGE(TAG, "the radio stopped delivering");
    s_state = MUSE_RADIO_FAILED;
    vTaskDelete(NULL);
}

void muse_spectrum_listen(void)
{
    esp_pm_lock_handle_t awake;
    s_state = MUSE_RADIO_FAILED;
    s_lock = xSemaphoreCreateMutex();
    s_heard = heap_caps_aligned_alloc(16, sizeof(*s_heard), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);   /* as its table for the vector unit */
    s_density = heap_caps_calloc(MUSE_SPECTRUM_DENSITY_DB, sizeof(*s_density), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_lock || !s_heard || !s_density || esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, TAG, &awake) != ESP_OK) return;
    esp_pm_lock_acquire(awake);
    muse_spectrum_init(s_heard, s_density);
    if (!muse_spectrum_radio_start()) {
        ESP_LOGE(TAG, "the radio didn't start");
    } else if (xTaskCreatePinnedToCore(listen, TAG, STACK, NULL, 1, NULL, !MUSE_UI_CORE) == pdPASS) {
        s_state = MUSE_RADIO_RUNNING;
    }
}

int muse_spectrum_read(muse_spectrum_sweep_t *sweep)
{
    if (s_state != MUSE_RADIO_RUNNING) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool any = muse_spectrum_take(s_heard, sweep);
    xSemaphoreGive(s_lock);
    return any ? sizeof(*sweep) : 0;
}

int muse_spectrum_ssids(const muse_spectrum_ssid_t **list)
{
    *list = s_ssids.list;
    return muse_spectrum_mode() && s_ssids.count > 0 && s_ssids.count <= MUSE_SPECTRUM_SSIDS ? s_ssids.count : 0;
}

int muse_spectrum_read_density(muse_spectrum_density_t density)
{
    if (s_state != MUSE_RADIO_RUNNING) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool any = s_heard->counted;
    if (any) muse_spectrum_take_density(s_heard, density);
    xSemaphoreGive(s_lock);
    return any ? sizeof(muse_spectrum_density_t) : 0;
}
