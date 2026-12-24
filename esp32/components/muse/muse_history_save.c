/* The usage history's copy on the microSD card (Save to SD Card): text, as the console prints it, for "amulet history FILE".
 * The card is in use only while a batch is written. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "muse_card.h"
#include "muse_history.h"
#include "muse_settings.h"

#define NAME "amulet-history.txt"
#define OLD_NAME "amulet-history-old.txt"
#define FULL (4 * 1024 * 1024)   /* some two months: then it becomes the old one, in place of the last */
#define BATCH 32
#define STACK (6 * 1024)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char *TAG = "muse_history";

static atomic_bool s_saving;
static uint32_t s_saved;         /* the first event not on the card; the running save's */
static atomic_uint s_due;        /* the event to save again at */
static atomic_int s_result = MUSE_HISTORY_NOT_SAVED;

static bool put(FIL *file, const char *text)
{
    UINT put = 0;
    return f_write(file, text, strlen(text), &put) == FR_OK && put == strlen(text);
}

/* All or nothing, as far as the card lets it: what a failed batch left is cut off again. */
static bool append(FIL *file)
{
    char line[MUSE_HISTORY_LINE];
    uint32_t seq = s_saved;
    muse_history_event_t event;
    FSIZE_t start = f_size(file);
    bool ok = true;
    for (; ok && muse_history_read(&seq, &event); seq++) {
        muse_history_event_line(line, "event", seq, &event);
        ok = put(file, line);
    }
    muse_history_end_line(line, seq, 0);
    if (ok && put(file, line) && f_sync(file) == FR_OK) {
        s_saved = seq;
        return true;
    }
    if (f_lseek(file, start) == FR_OK) f_truncate(file);
    return false;
}

static bool save(void)
{
    if (!muse_card_open()) return false;
    bool saved = false;
    FILINFO *info = heap_caps_calloc(1, sizeof(*info), PSRAM);
    FIL *file = heap_caps_calloc(1, sizeof(*file), PSRAM);
    if (info && file) {
        if (f_stat(NAME, info) == FR_OK && info->fsize >= FULL) {
            f_unlink(OLD_NAME);
            f_rename(NAME, OLD_NAME);
        }
        if (f_open(file, NAME, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
            saved = append(file);
            saved = f_close(file) == FR_OK && saved;
        }
    }
    heap_caps_free(info);
    heap_caps_free(file);
    muse_card_close();
    return saved;
}

static void save_task(void *arg)
{
    (void)arg;
    uint32_t first = s_saved;
    int64_t start_us = esp_timer_get_time();
    bool saved = save();
    if (saved) {
        ESP_LOGI(TAG, "%u events saved to the card in %d ms, %u B of stack left", (unsigned)(s_saved - first),
                 (int)((esp_timer_get_time() - start_us) / 1000), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    } else {
        ESP_LOGW(TAG, "not saved to the card");
    }
    atomic_store(&s_result, saved ? MUSE_HISTORY_SAVED : MUSE_HISTORY_NOT_WRITTEN);
    atomic_store(&s_due, muse_history_next() + BATCH);   /* after a failure too: a missing card isn't asked for each time */
    atomic_store(&s_saving, false);
    vTaskDeleteWithCaps(NULL);
}

static void start(void)
{
    if (atomic_exchange(&s_saving, true)) return;
    if (xTaskCreatePinnedToCoreWithCaps(save_task, "history", STACK, NULL, 2, NULL, 0, PSRAM) != pdPASS) {
        atomic_store(&s_saving, false);
    }
}

static bool wanted(void)
{
    return muse_settings_history_card() && muse_settings_history_kb();
}

void muse_history_save_tick(void)
{
    if (wanted() && (int32_t)(muse_history_next() - atomic_load(&s_due)) >= 0) start();
}

void muse_history_save_now(int wait_ms)
{
    if (!wanted()) return;
    start();
    for (; wait_ms > 0 && atomic_load(&s_saving); wait_ms -= 20) vTaskDelay(pdMS_TO_TICKS(20));
}

muse_history_saved_t muse_history_save_result(void)
{
    return atomic_load(&s_saving) ? MUSE_HISTORY_SAVING : atomic_load(&s_result);
}
