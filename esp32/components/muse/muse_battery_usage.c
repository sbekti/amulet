#include "muse_battery_usage.h"

#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "muse_clock.h"
#include "muse_history.h"
#include "muse_music.h"
#include "muse_recorder.h"
#include "nvs.h"

#define NVS_NS "muse_battery"   /* an owner change and a factory reset erase it (main/owner_data.c) */
#define KEY "usage"

static const char *TAG = "muse_usage";
static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
static EXT_RAM_BSS_ATTR muse_usage_t s_usage;
static EXT_RAM_BSS_ATTR muse_usage_run_t s_run;

/* Held through a write too, so that none of the last owner's comes after a forget. */
static void lock(void)
{
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&mux);
    bool first = !s_lock;
    if (first) s_lock = xSemaphoreCreateMutexStatic(&s_lock_memory);
    portEXIT_CRITICAL(&mux);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!first) return;
    nvs_handle_t nvs;
    size_t size = sizeof(s_usage);
    if (nvs_open(NVS_NS, NVS_READONLY, &nvs) != ESP_OK) return;
    if (nvs_get_blob(nvs, KEY, &s_usage, &size) != ESP_OK || size != sizeof(s_usage) || s_usage.version != MUSE_USAGE_VERSION) {
        memset(&s_usage, 0, sizeof(s_usage));
    }
    nvs_close(nvs);
}
static void unlock(void) { xSemaphoreGive(s_lock); }

/* Under the lock. */
static void write(bool erase)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = erase ? nvs_erase_key(nvs, KEY) : nvs_set_blob(nvs, KEY, &s_usage, sizeof(s_usage));
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err != ESP_OK && !(erase && err == ESP_ERR_NVS_NOT_FOUND)) ESP_LOGW(TAG, "not saved: %s", esp_err_to_name(err));
}

/* The one thing that counts now, and what it switches on. */
static void what_runs(muse_usage_now_t *now, char app[MUSE_USAGE_ID])
{
    bool talks = muse_history_state(MUSE_HISTORY_TALK, NULL) == 1, runs = muse_history_state(MUSE_HISTORY_APP, app) == 1;
    now->screen = muse_history_state(MUSE_HISTORY_SCREEN, NULL) == 2;
    now->sound = talks || muse_recorder_on() || muse_music_playing();
    now->user = talks                 ? MUSE_USAGE_MUSE
                : now->screen         ? runs ? app : MUSE_USAGE_HOME
                : muse_recorder_on()  ? MUSE_RECORDER_APP
                : muse_music_playing() ? "music"
                                      : MUSE_USAGE_ASLEEP;
}

void muse_battery_usage_note(const muse_power_t *power)
{
    char app[MUSE_USAGE_ID] = "";
    muse_usage_now_t now = {
        .up_ms = esp_timer_get_time() / 1000, .pct = power->battery_pct, .usb = power->usb, .charging = power->charging, .full = power->charge_done,
    };
    struct tm local;
    if (muse_clock_local(&local)) {   /* the time and the zone are known */
        int64_t ms;
        int16_t offset_min;
        uint8_t flags;
        muse_clock_get(&ms, &offset_min, &flags);
        now.utc = (uint32_t)(ms / 1000);
        uint32_t minutes = now.utc / 60 + offset_min;
        now.day = minutes / (24 * 60);
        now.hour = (uint8_t)(minutes / 60 % 24);
        now.minute = (uint8_t)(minutes % 60);
    }
    what_runs(&now, app);
    lock();
    if (muse_usage_note(&s_usage, &s_run, &now)) write(false);
    unlock();
}

void muse_battery_usage_save(void)
{
    lock();
    if (s_usage.version) write(false);
    unlock();
}

void muse_battery_usage_forget(void)
{
    lock();
    memset(&s_usage, 0, sizeof(s_usage));
    memset(&s_run, 0, sizeof(s_run));
    write(true);
    unlock();
}

void muse_battery_usage_read(muse_usage_t *out)
{
    lock();
    *out = s_usage;
    unlock();
}
