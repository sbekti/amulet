#include "muse_spectrum.h"

#include <stdatomic.h>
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
#include "lvgl.h"

#include "muse_app_view.h"
#include "muse_charm_ui.h"
#include "muse_keep.h"
#include "muse_mem.h"
#include "muse_music.h"
#include "muse_recorder.h"
#include "muse_passcode.h"
#include "muse_restart.h"
#include "muse_spectrum_radio.h"
#include "muse_voice.h"

/* The device's state, as the app has it. */
enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING, RECORDS, STATES };
enum { FAILED_CAPTURES = 100, LOGGED_CAPTURES = 1000, STACK = 8192, SCAN_STACK = 4096 };

static const char *TAG = "spectrum";
static volatile int s_state = OFF;
static atomic_bool s_leaving;
static SemaphoreHandle_t s_lock;   /* of s_heard */
static muse_spectrum_t *s_heard;
static uint16_t (*s_density)[MUSE_SPECTRUM_LEVELS];
static lv_obj_t *s_cover;
/* RTC memory outlasts the restart, and only one into the mode reads it: that has just written it. */
static RTC_NOINIT_ATTR struct { int count; muse_spectrum_ssid_t list[MUSE_SPECTRUM_SSIDS]; } s_ssids;

bool muse_spectrum_mode(void)
{
    return muse_restart_boot_was(MUSE_RESTART_SPECTRUM);
}

/* ---- The device ---- */

/* What the restart would cut short. */
static int state(void)
{
    muse_keep_t time;
    if (s_state != OFF) return s_state;
    if (muse_voice_in_call()) return IN_CALL;
    if (muse_recorder_on()) return RECORDS;
    if (muse_keep_first(&time)) return TIMER_RUNS;
    if (muse_music_playing()) return MUSIC_PLAYS;
    if (muse_voice_notes_saved()) return NOTE_WAITS;
    return muse_spectrum_updating() ? UPDATING : OFF;
}

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    values[0] = state();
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

static bool can_start(void)
{
    int now = state();
    return now == OFF || now == FAILED;
}

/* The networks' names, while there is Wi-Fi: without any, the restart goes on. The scan takes seconds, in which a call can begin
 * or the app close. */
static void leave(void *arg)
{
    (void)arg;
    s_ssids.count = 0;
    muse_spectrum_scan(keep_ssid);
    if (can_start() && muse_spectrum_app_open()) {
        muse_passcode_keep_open();
        muse_restart_soon(MUSE_RESTART_SPECTRUM);
    } else {
        atomic_store(&s_leaving, false);
    }
    vTaskDelete(NULL);
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev, (void)params, (void)n, (void)text;
    if (action != 0) return -1;
    if (!can_start()) return CAPABILITY_BUSY;
    if (muse_passcode_guest_blocks()) return CAPABILITY_BUSY;   /* the restart would end Guest Mode */
    if (atomic_exchange(&s_leaving, true)) return 0;
    if (xTaskCreate(leave, TAG, SCAN_STACK, NULL, 1, NULL) == pdPASS) return 0;
    atomic_store(&s_leaving, false);
    return CAPABILITY_BUSY;
}

static const capability_field_t FIELDS[] = { { "state", "", 0, STATES - 1 } };
static const capability_action_t ACTIONS[] = {
    { "start", "Restarts the charm to listen, without Wi-Fi, Bluetooth and Muse until the Spectrum app closes.", NULL, 0, false },
};
static const capability_t DEVICE = {
    .name = MUSE_SPECTRUM_APP,
    .desc = "The 2.4 GHz band, for the Spectrum app. State: 0 off, 1 listening, 2 the radio failed, or what keeps it from starting: "
            "3 a call, 4 a timer, 5 music, 6 a voice note to send, 7 an update.",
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
    s_state = FAILED;
    vTaskDelete(NULL);
}

void muse_spectrum_listen(void)
{
    esp_pm_lock_handle_t awake;
    s_state = FAILED;
    s_lock = xSemaphoreCreateMutex();
    s_heard = heap_caps_aligned_alloc(16, sizeof(*s_heard), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);   /* as its table for the vector unit */
    s_density = heap_caps_calloc(MUSE_SPECTRUM_DENSITY_DB, sizeof(*s_density), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_lock || !s_heard || !s_density || esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, TAG, &awake) != ESP_OK) return;
    esp_pm_lock_acquire(awake);
    muse_spectrum_init(s_heard, s_density);
    if (!muse_spectrum_radio_start()) {
        ESP_LOGE(TAG, "the radio didn't start");
    } else if (xTaskCreatePinnedToCore(listen, TAG, STACK, NULL, 1, NULL, !MUSE_UI_CORE) == pdPASS) {
        s_state = RUNNING;
    }
}

int muse_spectrum_read(muse_spectrum_sweep_t *sweep)
{
    if (s_state != RUNNING) return -1;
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
    if (s_state != RUNNING) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool any = s_heard->counted;
    if (any) muse_spectrum_take_density(s_heard, density);
    xSemaphoreGive(s_lock);
    return any ? sizeof(muse_spectrum_density_t) : 0;
}

/* ---- The screen before and after the app ---- */

void muse_spectrum_cover(const char *text)
{
    muse_app_view_lock();
    if (!s_cover) {
        s_cover = lv_label_create(lv_screen_active());
        lv_obj_remove_style_all(s_cover);
        lv_obj_set_size(s_cover, lv_pct(100), lv_pct(100));
        lv_obj_add_flag(s_cover, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it is there to touch */
        lv_obj_set_style_bg_color(s_cover, lv_color_hex(MUSE_CHARM_BACKGROUND), 0);
        lv_obj_set_style_bg_opa(s_cover, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(s_cover, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
        lv_obj_set_style_text_align(s_cover, LV_TEXT_ALIGN_CENTER, 0);
        muse_charm_text(s_cover, MUSE_CHARM_LABEL);
        lv_obj_set_style_pad_top(s_cover, (lv_display_get_vertical_resolution(NULL) - lv_font_get_line_height(muse_charm_font(MUSE_CHARM_LABEL))) / 2, 0);
    }
    if (strcmp(lv_label_get_text(s_cover), text)) lv_label_set_text(s_cover, text);
    muse_app_view_unlock();
}
