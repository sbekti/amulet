/* Screenshots on the microSD card (docs/superpowers/specs/2026-12-26-screenshot-design.md). */
#include "muse_screenshot.h"

#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "muse_app_view.h"
#include "muse_card.h"
#include "muse_clock.h"
#include "muse_passcode_ui.h"
#include "muse_png.h"
#include "muse_settings_ui.h"
#include "muse_ui.h"

#define FOLDER "Screenshots"
#define NAMES 1000         /* tried for one moment */
#define STACK (12 * 1024)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define TRY_AGAIN "Try again."

static const char *TAG = "muse_screenshot";

static atomic_bool s_saving;
static _Atomic(const char *) s_problem;

static bool put(void *file, const void *data, size_t len)
{
    UINT put = 0;
    return f_write(file, data, len, &put) == FR_OK && put == len;
}

/* Into a new file, named after the time. */
static bool save_on_card(const lv_draw_buf_t *picture)
{
    char at[24] = "", again[16] = "", name[80];
    struct tm now;
    if (muse_clock_local(&now)) strftime(at, sizeof(at), "_%Y%m%d-%H%M%S", &now);
    f_mkdir(FOLDER);   /* or it's there */
    FIL file;
    FRESULT result = FR_EXIST;
    for (int i = 2; result == FR_EXIST && i <= NAMES; i++) {
        snprintf(name, sizeof(name), FOLDER "/Screenshot%s%s.png", at, again);
        result = f_open(&file, name, FA_WRITE | FA_CREATE_NEW);
        snprintf(again, sizeof(again), "-%d", i);
    }
    if (result != FR_OK) return false;
    bool ok = muse_png_write((const uint16_t *)picture->data, picture->header.w, picture->header.h, put, &file);
    ok = f_close(&file) == FR_OK && ok;
    if (!ok) f_unlink(name);
    return ok;
}

/* NULL: saved. Else what to tell the person. */
static const char *save(void)
{
    lv_draw_buf_t *picture = muse_ui_capture();
    if (!picture) return muse_settings_private_screen() ? "This page is private." : TRY_AGAIN;
    bool saved = false;
    if (muse_card_open()) {
        saved = save_on_card(picture);
        muse_card_close();
    }
    lv_draw_buf_destroy(picture);
    return saved ? NULL : MUSE_CARD_ADVICE;
}

static void say(const char *text)
{
    muse_app_view_lock();
    muse_passcode_ui_toast(text);
    muse_app_view_unlock();
}

static void save_task(void *arg)
{
    (void)arg;
    int64_t start_us = esp_timer_get_time();
    say("");   /* the last one's isn't in the picture */
    const char *problem = save();
    if (problem) {
        ESP_LOGW(TAG, "not saved: %s", problem);
        atomic_store(&s_problem, problem);
    } else {
        ESP_LOGI(TAG, "saved in %d ms, %u B of stack left", (int)((esp_timer_get_time() - start_us) / 1000),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        say("Screenshot saved");
    }
    atomic_store(&s_saving, false);
    vTaskDeleteWithCaps(NULL);
}

void muse_screenshot_take(void)
{
    if (atomic_exchange(&s_saving, true)) return;
    if (xTaskCreatePinnedToCoreWithCaps(save_task, "screenshot", STACK, NULL, 2, NULL, 0, PSRAM) != pdPASS) {
        atomic_store(&s_problem, TRY_AGAIN);
        atomic_store(&s_saving, false);
    }
}

void muse_screenshot_wait(int wait_ms)
{
    for (; wait_ms > 0 && atomic_load(&s_saving); wait_ms -= 20) vTaskDelay(pdMS_TO_TICKS(20));
}

const char *muse_screenshot_problem(void)
{
    return atomic_exchange(&s_problem, NULL);
}
