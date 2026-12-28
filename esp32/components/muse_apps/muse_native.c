/*
 * Native apps (muse_native.h): one PSRAM block of code and data, run while the app is on the screen.
 *
 * The ESP32-S3 maps instructions and data through one table: what the heap gives at 0x3Cxxxxxx can be run at
 * 0x42xxxxxx. The module was linked for that, so its addresses all move by the same amount.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "muse_native.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_cache.h"
#include "esp_flash.h"
#include "esp_flash_chips/esp_flash_types.h"
#include "esp_flash_chips/spi_flash_chip_driver.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_pm.h"
#include "esp_secure_boot.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "mbedtls/md.h"

#include "mg_ble.h"
#include "muse_app_view.h"
#include "muse_apps_catalog.h"
#include "muse_apps_online.h"
#include "muse_apps_priv.h"
#include "muse_battery.h"
#include "muse_board.h"
#include "muse_charm_ui.h"
#include "muse_clip.h"
#include "muse_keep.h"
#include "muse_recorder.h"
#include "muse_lvgl_hold.h"
#include "muse_native_api.h"
#include "muse_restart.h"
#include "muse_stack.h"
#include "muse_state.h"
#include "muse_ui.h"

#define DATA_TO_CODE 0x06000000
#define DATA_SUBTYPE 0x4D       /* mg_queue (partitions_muse.csv) */
#define SECTOR 4096
#define HEAD 16                 /* what data_write writes last */
#define MODULE_MAX (512 * 1024)
#define STOP_MS 2000
#define WAKE_MS 3000
#define READERS 4
#define NO_MEMORY "Not enough memory. Restart the charm, then try again."

static const char *TAG = "native";
static const esp_partition_t *s_part;   /* mg_queue: the data, then what the app saves */
static bool (*s_stopping)(void);
static atomic_bool s_back;   /* left was pressed: before the game runs, it doesn't start */
static bool leaving(void) { return atomic_load(&s_back) || s_stopping(); }
static atomic_uint s_buttons;
static atomic_int s_running;
#define TASKS_MAX 4
static TaskHandle_t s_tasks[TASKS_MAX];

/* ---- What the module holds, freed whole when it ends ---- */

typedef struct owned {
    struct owned *next, **link;
    SemaphoreHandle_t sem;   /* NULL: memory, which follows */
    max_align_t memory[];
} owned_t;
static owned_t *s_owned;
static portMUX_TYPE s_owned_lock = portMUX_INITIALIZER_UNLOCKED;

static void own(owned_t *o)
{
    portENTER_CRITICAL(&s_owned_lock);
    o->next = s_owned;
    o->link = &s_owned;
    if (s_owned) s_owned->link = &o->next;
    s_owned = o;
    portEXIT_CRITICAL(&s_owned_lock);
}

static void disown(owned_t *o)
{
    portENTER_CRITICAL(&s_owned_lock);
    *o->link = o->next;
    if (o->next) o->next->link = o->link;
    portEXIT_CRITICAL(&s_owned_lock);
    if (o->sem) vSemaphoreDelete(o->sem);
    heap_caps_free(o);
}

static void *host_alloc(size_t bytes, bool internal)
{
    owned_t *o = heap_caps_malloc(sizeof(*o) + bytes, internal ? MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT : MALLOC_CAP_SPIRAM);
    if (!o) return NULL;
    o->sem = NULL;
    own(o);
    return o->memory;
}

static void host_free(void *memory)
{
    if (memory) disown((owned_t *)((char *)memory - offsetof(owned_t, memory)));
}

static void *host_sem_new(int max, int count)
{
    owned_t *o = heap_caps_malloc(sizeof(*o), MALLOC_CAP_SPIRAM);
    SemaphoreHandle_t sem = o ? xSemaphoreCreateCounting(max, count) : NULL;
    if (!sem) {
        heap_caps_free(o);
        return NULL;
    }
    o->sem = sem;
    own(o);
    return o;
}

static bool host_sem_take(void *sem, uint32_t ms)
{
    return xSemaphoreTake(((owned_t *)sem)->sem, pdMS_TO_TICKS(ms)) == pdTRUE;
}
static bool host_sem_give(void *sem) { return xSemaphoreGive(((owned_t *)sem)->sem) == pdTRUE; }
static int host_sem_count(void *sem) { return uxSemaphoreGetCount(((owned_t *)sem)->sem); }

typedef struct {
    void (*run)(void *);
    void *arg;
} start_t;

/* The module's function returns here, so once s_running is 0 nothing runs the module's code. A task with its stack in
 * PSRAM mustn't delete itself (muse_stack.h): it waits for end_tasks. */
static void task(void *arg)
{
    start_t start = *(start_t *)arg;
    heap_caps_free(arg);
    start.run(start.arg);
    atomic_fetch_sub(&s_running, 1);
    vTaskSuspend(NULL);
}

static bool end_tasks(void)
{
    for (int ms = 0; atomic_load(&s_running); ms += 10) {
        if (ms >= STOP_MS) return false;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    for (int i = 0; i < TASKS_MAX; i++) {
        if (!s_tasks[i]) continue;
        while (eTaskGetState(s_tasks[i]) != eSuspended) vTaskDelay(1);
        vTaskDeleteWithCaps(s_tasks[i]);
        s_tasks[i] = NULL;
    }
    return true;
}

static bool host_task(void (*run)(void *), void *arg, const char *name, uint32_t stack, int core, int priority)
{
    int slot = 0;
    while (slot < TASKS_MAX && s_tasks[slot]) slot++;
    start_t *start = slot < TASKS_MAX ? heap_caps_malloc(sizeof(*start), MALLOC_CAP_SPIRAM) : NULL;
    if (!start) return false;
    *start = (start_t){run, arg};
    atomic_fetch_add(&s_running, 1);
    if (xTaskCreatePinnedToCoreWithCaps(task, name, stack, start, priority, &s_tasks[slot], core,
                                        MALLOC_CAP_SPIRAM) == pdPASS) {
        return true;
    }
    atomic_fetch_sub(&s_running, 1);
    heap_caps_free(start);
    return false;
}

static void *host_self(void) { return xTaskGetCurrentTaskHandle(); }

/* ---- Flash: read in place by the module, written by anyone ---- */

/* With code in PSRAM, ESP-IDF leaves the cache on while flash is erased or written, and a read of mapped flash then gets
 * garbage. So the commands that write also take every reader's permit, behind a gate: while one waits for them no reader
 * takes another. They are put in at boot, and stay. */
static SemaphoreHandle_t s_readers, s_gate;
static const spi_flash_chip_t *s_flash;   /* the chip's own commands. NULL: no guard, so no app runs */
static const esp_flash_os_functions_t *s_flash_os;
static atomic_uint s_flash_writes;

static void keep_readers_out(void)
{
    xSemaphoreTake(s_gate, portMAX_DELAY);
    for (int i = 0; i < READERS; i++) xSemaphoreTake(s_readers, portMAX_DELAY);
    atomic_fetch_add(&s_flash_writes, 1);
}

static void let_readers_in(void)
{
    for (int i = 0; i < READERS; i++) xSemaphoreGive(s_readers);
    xSemaphoreGive(s_gate);
}

/* Not for a crash dump, which has no tasks to wait for: ESP-IDF then takes the chip's os_func away. */
#define GUARDED(command, parameters, ...) \
    static esp_err_t guarded_##command parameters \
    { \
        bool guard = chip->os_func == s_flash_os; \
        if (guard) keep_readers_out(); \
        esp_err_t err = s_flash->command(__VA_ARGS__); \
        if (guard) let_readers_in(); \
        return err; \
    }
GUARDED(erase_sector, (esp_flash_t *chip, uint32_t at), chip, at)
GUARDED(erase_block, (esp_flash_t *chip, uint32_t at), chip, at)
GUARDED(program_page, (esp_flash_t *chip, const void *bytes, uint32_t at, uint32_t len), chip, bytes, at, len)

void muse_native_start(void)
{
    static spi_flash_chip_t guarded;
    s_readers = xSemaphoreCreateCounting(READERS, READERS);
    s_gate = xSemaphoreCreateCounting(1, 1);
    if (!s_readers || !s_gate) return;
    s_flash = esp_flash_default_chip->chip_drv;
    s_flash_os = esp_flash_default_chip->os_func;
    guarded = *s_flash;
    guarded.erase_sector = guarded_erase_sector;
    guarded.erase_block = guarded_erase_block;
    guarded.program_page = guarded_program_page;
    esp_flash_default_chip->chip_drv = &guarded;
}

static void host_flash_enter(void)
{
    xSemaphoreTake(s_gate, portMAX_DELAY);
    xSemaphoreTake(s_readers, portMAX_DELAY);
    xSemaphoreGive(s_gate);
}

static void host_flash_leave(void) { xSemaphoreGive(s_readers); }

/* ---- The rest of the module's table ---- */

static void host_log(const char *line) { ESP_LOGI(TAG, "%s", line); }
static int64_t host_time_us(void) { return esp_timer_get_time(); }
static void host_sleep_ms(uint32_t ms) { ms ? vTaskDelay(pdMS_TO_TICKS(ms)) : taskYIELD(); }
static unsigned host_core(void) { return xPortGetCoreID(); }
static unsigned host_buttons(void) { return atomic_fetch_and(&s_buttons, ~4u); }

static int host_text(const char *text, bool note, uint8_t *gray, int stride, int rows)
{
    const lv_font_t *font = muse_charm_font(note ? MUSE_CHARM_BODY : MUSE_CHARM_SECONDARY);
    int at = 0;
    for (; *text; text++) {
        lv_font_glyph_dsc_t g = {0};
        if (!lv_font_get_glyph_dsc(font, &g, (uint8_t)text[0], (uint8_t)text[1])) continue;
        g.req_raw_bitmap = 1;   /* 4 bits a pixel, without gaps: from the font itself, as LVGL's own call clears this */
        const uint8_t *bits = g.box_w && g.format == LV_FONT_GLYPH_FORMAT_A4 ? g.resolved_font->get_glyph_bitmap(&g, NULL) : NULL;
        int left = at + g.ofs_x, top = font->line_height - font->base_line - g.box_h - g.ofs_y;
        for (int i = 0; bits && i < g.box_w * g.box_h; i++) {
            int x = left + i % g.box_w, y = top + i / g.box_w;
            if (x >= 0 && x < stride && y >= 0 && y < rows) gray[y * stride + x] = (bits[i / 2] >> (i % 2 ? 0 : 4) & 15) * 17;
        }
        at += g.adv_w;
    }
    return at < stride ? at : stride;
}

static int host_touches(int16_t at[2][2])
{
    int n = muse_board->touch_points(at);
    if (n) muse_state_poke();   /* LVGL, which counts touches as use, is paused */
    return n;
}

/* Asleep: the person left it alone, or turned the screen off. Time over and an empty battery are for LVGL, which is
 * paused, to show. */
static bool host_stopping(void)
{
    return muse_state_asleep() || !muse_keep_wake_in_s() || muse_battery_low_level() >= MUSE_BATTERY_LEVEL_CRITICAL || s_stopping();
}

static bool host_data_write(size_t at, const void *bytes, size_t len)
{
    const uint8_t *from = bytes;
    return esp_partition_erase_range(s_part, at, (len + SECTOR - 1) & ~(SECTOR - 1)) == ESP_OK &&
           (len <= HEAD || esp_partition_write(s_part, at + HEAD, from + HEAD, len - HEAD) == ESP_OK) &&
           esp_partition_write(s_part, at, from, len < HEAD ? len : HEAD) == ESP_OK;
}

void muse_native_button(int button, bool down)
{
    unsigned bit = button == MUSE_APP_BUTTON_PRIMARY ? 1 : button == MUSE_APP_BUTTON_SECONDARY ? 2 : button == MUSE_APP_BUTTON_ENTER ? 4 : 0;
    if (down && button == MUSE_APP_BUTTON_SECONDARY) atomic_store(&s_back, true);
    if (down) atomic_fetch_or(&s_buttons, bit);
    else atomic_fetch_and(&s_buttons, ~bit);
}

/* ---- The module ---- */

const uint8_t *muse_native_find(const uint8_t *app, size_t len, size_t *module_len)
{
    return muse_apps_find_section(app, len, "gadget.native", module_len);
}

/* Mapping stops the cache, and checking the signature maps the running firmware's, so both are done on a stack in
 * internal RAM (muse_stack.h). */
typedef struct {
    const ets_secure_boot_signature_t *signature;
    bool with_data;   /* mg_queue is mapped too */
    uint8_t digest[32];
    const void *at;
    esp_partition_mmap_handle_t handle;
    esp_err_t err;
    TaskHandle_t caller;
} map_job_t;

static void map_task(void *arg)
{
    map_job_t *job = arg;
    if (job->signature) {
        job->err = esp_secure_boot_verify_sbv2_signature_block(job->signature, job->digest, NULL);
        if (job->err == ESP_OK && job->with_data) job->err = esp_partition_mmap(s_part, 0, s_part->size, ESP_PARTITION_MMAP_DATA, &job->at, &job->handle);
    } else {
        esp_partition_munmap(job->handle);
    }
    xTaskNotifyGive(job->caller);
    vTaskDelete(NULL);
}

static bool map(map_job_t *job)
{
    job->caller = xTaskGetCurrentTaskHandle();
    job->err = ESP_ERR_NO_MEM;
    if (xTaskCreate(map_task, "native_map", 6144, job, 5, NULL) != pdPASS) return false;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return job->err == ESP_OK;
}

/* The header of the module, if it is of that kind and the section is as long as it says. */
static const muse_native_header_t *header(const uint8_t *module, size_t len, uint32_t magic, uint32_t api, size_t data_most)
{
    const muse_native_header_t *h = (const muse_native_header_t *)module;
    if (len < sizeof(*h) || h->magic != magic || h->api != api || h->image > MODULE_MAX ||
        h->zero > MODULE_MAX || h->relocs > h->image / 4 || h->entry >= h->image || h->data > data_most) return NULL;
    size_t signed_len = (sizeof(*h) + h->image + h->relocs * 4 + SECTOR - 1) & ~(SECTOR - 1);
    return len == signed_len + sizeof(ets_secure_boot_signature_t) ? h : NULL;
}

/* The module at the address it runs at, or NULL. */
static uint8_t *load(const muse_native_header_t *h)
{
    uint8_t *block = heap_caps_aligned_alloc(64, h->image + h->zero, MALLOC_CAP_SPIRAM);
    if (!block) return NULL;
    const uint8_t *image = (const uint8_t *)(h + 1);
    const uint32_t *relocs = (const uint32_t *)(image + h->image);
    memcpy(block, image, h->image);
    memset(block + h->image, 0, h->zero);
    uint32_t move = (uint32_t)block - 0x3C000000 - h->link_base;
    for (uint32_t i = 0; i < h->relocs; i++) *(uint32_t *)(block + relocs[i]) += move;
    size_t code = (h->image + 63) & ~63u;
    if (esp_cache_msync(block, code, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED) == ESP_OK &&
        esp_cache_msync(block + DATA_TO_CODE, code, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST) == ESP_OK) {
        return block;
    }
    heap_caps_free(block);
    return NULL;
}

/* Whether the firmware's key signed it, and with_data its data is mapped. */
static bool verify(const uint8_t *module, size_t len, map_job_t *job)
{
    size_t signed_len = len - sizeof(*job->signature);
    job->signature = (const ets_secure_boot_signature_t *)(module + signed_len);
    return !mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), module, signed_len, job->digest) && map(job);
}

void *muse_native_load(uint8_t *package, size_t len, const char *section, uint32_t magic, uint32_t api, void **entry)
{
    const uint8_t *found = muse_apps_find_section(package, len, section, &len);
    if (!found) return NULL;
    memmove(package, found, len);   /* aligned, which a section isn't */
    const muse_native_header_t *h = header(package, len, magic, api, 0);
    map_job_t *job = h ? heap_caps_calloc(1, sizeof(*job), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;   /* as muse_native_run's */
    uint8_t *block = job && verify(package, len, job) ? load(h) : NULL;
    heap_caps_free(job);
    if (block) *entry = block + DATA_TO_CODE + h->entry;
    return block;
}

/* ---- Its data ---- */

typedef struct {
    lv_obj_t *text;
    size_t size;
    uint8_t *first;
} download_t;

/* One sector. The first is written last: a download cut short leaves nothing that looks like data. */
static bool take_sector(void *ctx, size_t at, const uint8_t *bytes)
{
    download_t *d = ctx;
    if (leaving()) return false;
    muse_state_poke();   /* the screen stays on */
    muse_app_view_lock();
    lv_label_set_text_fmt(d->text, "Getting the game: %u %%", (unsigned)(at * 100 / d->size));
    muse_app_view_unlock();
    if (!at) memcpy(d->first, bytes, SECTOR);
    return esp_partition_erase_range(s_part, at, SECTOR) == ESP_OK &&
           (!at || esp_partition_write(s_part, at, bytes, SECTOR) == ESP_OK);
}

static bool has_data(const muse_native_header_t *h, const void *data)
{
    char sha[MUSE_APPS_SHA_HEX + 1];
    host_flash_enter();
    muse_apps_sha256_hex(data, h->data, sha);
    host_flash_leave();
    return !strcmp(sha, h->data_sha256);
}

static const char *get_data(const muse_native_header_t *h, const void *data, const char *title)
{
    if (has_data(h, data)) return NULL;
    download_t d = {.size = h->data, .first = heap_caps_malloc(SECTOR, MALLOC_CAP_SPIRAM)};
    if (!d.first) return NO_MEMORY;
    if (!mg_ble_queue_lend()) {
        heap_caps_free(d.first);
        return "Its space isn't free yet. Connect your phone, or try again in a minute.";
    }
    muse_app_view_lock();
    lv_obj_t *dialog = muse_charm_dialog(muse_app_view_root(), title, "");
    d.text = muse_charm_dialog_detail(dialog);
    muse_app_view_unlock();
    char file[MUSE_APPS_SHA_HEX + 6];
    snprintf(file, sizeof(file), "%.64s.data", h->data_sha256);
    const char *code = muse_apps_online_fetch_sectors(file, h->data, take_sector, &d);
    bool ok = !code && esp_partition_write(s_part, 0, d.first, SECTOR) == ESP_OK && has_data(h, data);
    heap_caps_free(d.first);
    if (!ok) mg_ble_queue_forget("its download failed");
    return ok || leaving() ? NULL : code && !strcmp(code, "offline") ? "Connect to Wi-Fi to get the game." : "Couldn't get the game. Try again.";
}

/* ---- Running ---- */

static void host_draw(int x1, int y1, int x2, int y2, int rows, void (*fill)(uint8_t *dst, int stride, int row, int rows, void *arg),
                      void *arg)
{
    muse_ui_glow_held();
    muse_board->draw_frame(x1, y1, x2, y2, rows, fill, arg);
}

/* With the screen, the second core and full speed to itself. */
static const char *play(muse_native_entry_t entry, const uint8_t *data, size_t data_bytes)
{
    static EXT_RAM_BSS_ATTR muse_native_host_t host;
    host = (muse_native_host_t){
        .api = MUSE_NATIVE_API, .log = host_log, .format = vsnprintf, .time_us = host_time_us,
        .sleep_ms = host_sleep_ms, .core = host_core, .alloc = host_alloc, .free = host_free, .sem_new = host_sem_new,
        .sem_take = host_sem_take, .sem_give = host_sem_give, .sem_count = host_sem_count,
        .task = host_task, .self = host_self, .data = data, .data_bytes = (data_bytes + SECTOR - 1) & ~(SECTOR - 1),
        .flash_enter = host_flash_enter, .flash_leave = host_flash_leave, .data_write = host_data_write,
        .draw = host_draw, .text = host_text, .buttons = host_buttons, .touches = host_touches, .sound = muse_clip_set_source,
        .stopping = host_stopping,
    };
    const char *error = NULL;
    esp_pm_lock_handle_t fast = NULL;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "native", &fast) == ESP_OK) esp_pm_lock_acquire(fast);
    atomic_store(&s_buttons, 0);
    muse_app_view_take_buttons();
    muse_state_set_asleep(false);
    for (int ms = 0; muse_ui_dark() && ms < WAKE_MS; ms += 10) vTaskDelay(pdMS_TO_TICKS(10));
    muse_lvgl_hold(MUSE_LVGL_HOLD_VIDEO, true);
    muse_app_view_lock();
    int turned = muse_ui_rotation();
    (void)muse_ui_set_rotation_live(0);   /* its words are beside the buttons */
    muse_app_view_unlock();
    if (muse_ui_dark() || !muse_lvgl_hold_stopped()) {
        error = "The screen is busy. Try again.";
    } else {
        unsigned writes = atomic_load(&s_flash_writes);
        int result = entry(&host);
        if (!end_tasks()) {
            ESP_LOGE(TAG, "%d tasks didn't stop: restarting", atomic_load(&s_running));
            let_readers_in();   /* one of them may hold up what the restart saves */
            muse_restart_failure_soon();
            vTaskSuspend(NULL);
        }
        ESP_LOGI(TAG, "%u flash writes while it ran, its saves included", (unsigned)atomic_load(&s_flash_writes) - writes);
        if (result) error = "It stopped because of an error.";
    }
    muse_app_view_lock();
    (void)muse_ui_set_rotation_live(turned);   /* and all of LVGL's screen again */
    muse_app_view_unlock();
    muse_lvgl_hold(MUSE_LVGL_HOLD_VIDEO, false);
    if (fast) {
        esp_pm_lock_release(fast);
        esp_pm_lock_delete(fast);
    }
    while (s_owned) disown(s_owned);
    return error;
}

const char *muse_native_run(uint8_t *app, size_t len, const char *title, bool (*stopping)(void))
{
    if (muse_recorder_on()) {   /* its screen has no sign of that */
        free(app);
        return "Stop the recording first.";
    }
    s_stopping = stopping;
    atomic_store(&s_back, false);
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, DATA_SUBTYPE, "mg_queue");
    size_t module_len = 0;
    const uint8_t *found = muse_native_find(app, len, &module_len);
    /* Its words have to be aligned, which a section isn't. */
    uint8_t *module = found ? heap_caps_aligned_alloc(16, module_len, MALLOC_CAP_SPIRAM) : NULL;
    if (module) memcpy(module, found, module_len);
    free(app);
    const char *error = NO_MEMORY;
    uint8_t *block = NULL;
    static map_job_t job;   /* internal RAM: map_task writes it with the cache stopped */
    job = (map_job_t){0};
    const muse_native_header_t *h = NULL;
    if (module) {
        h = s_part && s_flash ? header(module, module_len, MUSE_NATIVE_MAGIC, MUSE_NATIVE_API, s_part->size) : NULL;
        error = "This charm can't run it.";
    }
    if (h) {
        job.with_data = true;
        if (!verify(module, module_len, &job)) {
            error = job.err == ESP_ERR_NO_MEM ? NO_MEMORY : "It isn't signed for this charm.";
        } else if (!(error = get_data(h, job.at, title)) && !leaving()) {
            block = load(h);
            muse_native_entry_t entry = (muse_native_entry_t)(block + DATA_TO_CODE + h->entry);
            size_t data_bytes = h->data;
            heap_caps_free(module);
            module = NULL;
            error = block ? play(entry, job.at, data_bytes) : NO_MEMORY;
        }
    }
    job.signature = NULL;
    if (job.at) map(&job);
    heap_caps_free(module);
    heap_caps_free(block);
    return error;
}
