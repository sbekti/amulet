#include "muse_keep.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "muse_clock.h"
#include "muse_state.h"

#define NVS_NS "muse_keep"   /* a key for each slot, so a change writes only its own */
#define SLOTS 4

enum { RUNNING, RUNG, SEEN };

static EXT_RAM_BSS_ATTR muse_keep_t s_kept[SLOTS];   /* all under s_lock */
static EXT_RAM_BSS_ATTR char s_on_screen[sizeof(s_kept[0].app)];
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_timer;

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

/* UTC in ms at esp_timer's 0; false until the clock is known. */
static bool utc_base(int64_t *ms)
{
    int16_t offset;
    uint8_t flags;
    muse_clock_get(ms, &offset, &flags);
    if (*ms == INT64_MIN) {
        return false;
    }
    *ms -= esp_timer_get_time() / 1000;
    return true;
}

static void save(int slot)
{
    muse_keep_t k = s_kept[slot];
    char key[2] = { (char)('0' + slot), 0 };
    int64_t base;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        if (k.kind != MUSE_KEEP_NONE && utc_base(&base)) {
            k.at = base + k.at / 1000;
            k.utc = true;
            err = nvs_set_blob(h, key, &k, sizeof(k));
        } else {
            err = nvs_erase_key(h, key);
            if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        }
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) ESP_LOGW("keep", "%s's time isn't saved: %s", k.app, esp_err_to_name(err));
}

/* Wakes the charm for the next countdown to end. */
static void arm(void)
{
    int64_t now = esp_timer_get_time(), next = 0;
    for (int i = 0; i < SLOTS; i++) {
        const muse_keep_t *k = &s_kept[i];
        if (k->kind == MUSE_KEEP_COUNTDOWN && !k->utc && k->at > now && (!next || k->at < next)) {
            next = k->at;
        }
    }
    esp_timer_stop(s_timer);
    if (next) {
        esp_timer_start_once(s_timer, (uint64_t)(next - now));
    }
}

/* What was saved, on this start's time, as soon as the clock is known. */
static void settle(void)
{
    int64_t base;
    bool settled = false;
    for (int i = 0; i < SLOTS; i++) {
        muse_keep_t *k = &s_kept[i];
        if (k->utc && utc_base(&base)) {
            k->at = (k->at - base) * 1000;
            k->utc = false;
            settled = true;
        }
    }
    if (settled) {
        arm();
    }
}

static muse_keep_t *find(const char *app)
{
    for (int i = 0; i < SLOTS; i++) {
        if (s_kept[i].kind != MUSE_KEEP_NONE && !strcmp(s_kept[i].app, app)) {
            return &s_kept[i];
        }
    }
    return NULL;
}

static void on_timer(void *arg)
{
    (void)arg;
    muse_state_set_asleep(false);
    if (xSemaphoreTake(s_lock, 0)) {
        arm();
        unlock();
    } else {   /* a save writes the flash: never wait for that in the timers' task */
        esp_timer_start_once(s_timer, 100 * 1000);
    }
}

void muse_keep_start(void)
{
    const esp_timer_create_args_t args = { .callback = on_timer, .name = "keep" };
    ESP_ERROR_CHECK(esp_timer_create(&args, &s_timer));
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        for (int i = 0; i < SLOTS; i++) {
            char key[2] = { (char)('0' + i), 0 };
            size_t n = sizeof(s_kept[i]);
            if (nvs_get_blob(h, key, &s_kept[i], &n) != ESP_OK || n != sizeof(s_kept[i])) {
                memset(&s_kept[i], 0, sizeof(s_kept[i]));
            }
        }
        nvs_close(h);
    }
    s_lock = xSemaphoreCreateMutex();
    assert(s_lock);
}

bool muse_keep_set(const char *app, const char *name, muse_keep_kind_t kind, int32_t ms, const char *text)
{
    lock();
    muse_keep_t *k = find(app);
    for (int i = 0; !k && kind != MUSE_KEEP_NONE && i < SLOTS; i++) {
        if (s_kept[i].kind == MUSE_KEEP_NONE) {
            k = &s_kept[i];
        }
    }
    if (k) {
        int64_t now = esp_timer_get_time(), us = ms * 1000LL;
        memset(k, 0, sizeof(*k));
        k->kind = kind;
        if (kind != MUSE_KEEP_NONE) {
            k->at = kind == MUSE_KEEP_COUNTDOWN ? now + us : now - us;
            snprintf(k->app, sizeof(k->app), "%s", app);
            snprintf(k->name, sizeof(k->name), "%s", name);
            snprintf(k->text, sizeof(k->text), "%s", text);
        }
        save(k - s_kept);
        arm();
    }
    unlock();
    return k || kind == MUSE_KEEP_NONE;
}

void muse_keep_forget(void)
{
    lock();
    memset(s_kept, 0, sizeof(s_kept));
    for (int i = 0; i < SLOTS; i++) {
        save(i);
    }
    arm();
    unlock();
}

bool muse_keep_get(const char *app, muse_keep_t *out)
{
    lock();
    settle();
    const muse_keep_t *k = find(app);
    bool kept = k && !k->utc;
    if (kept) {
        *out = *k;
    }
    unlock();
    return kept;
}

int32_t muse_keep_ms(const muse_keep_t *k)
{
    int64_t us = esp_timer_get_time() - k->at;
    if (k->kind == MUSE_KEEP_COUNTDOWN) {
        us = -us;
    }
    int64_t ms = us / 1000;
    return ms < 0 ? 0 : ms > INT32_MAX ? INT32_MAX : (int32_t)ms;
}

void muse_keep_on_screen(const char *app)
{
    lock();
    snprintf(s_on_screen, sizeof(s_on_screen), "%s", app);
    unlock();
}

bool muse_keep_due(muse_keep_t *out)
{
    bool due = false;
    lock();
    settle();
    int64_t now = esp_timer_get_time();
    for (int i = 0; !due && i < SLOTS; i++) {
        muse_keep_t *k = &s_kept[i];
        due = k->kind == MUSE_KEEP_COUNTDOWN && k->state == RUNNING && !k->utc && now >= k->at &&
              strcmp(k->app, s_on_screen);
        if (due) {
            k->state = RUNG;
            *out = *k;
        }
    }
    unlock();
    return due;
}

void muse_keep_seen(const char *app)
{
    lock();
    muse_keep_t *k = find(app);
    if (k) {
        k->state = SEEN;
        save(k - s_kept);
    }
    unlock();
}

int muse_keep_wake_in_s(void)
{
    lock();
    int64_t now = esp_timer_get_time();
    int seconds = -1;
    for (int i = 0; i < SLOTS; i++) {
        const muse_keep_t *k = &s_kept[i];
        if (k->kind != MUSE_KEEP_COUNTDOWN || k->state != RUNNING) continue;
        int left = k->utc || k->at <= now ? 0 : (int)((k->at - now) / 1000000);
        if (seconds < 0 || left < seconds) seconds = left;
    }
    unlock();
    return seconds;
}

bool muse_keep_first(muse_keep_t *out)
{
    const muse_keep_t *first = NULL;
    lock();
    settle();
    for (int i = 0; i < SLOTS; i++) {
        const muse_keep_t *k = &s_kept[i];
        if (k->kind == MUSE_KEEP_NONE || k->utc || k->state == SEEN) {
            continue;
        }
        /* The kinds are in order, and a countdown that's over ended before any still to end. */
        if (!first || k->kind < first->kind || (k->kind == first->kind && k->at < first->at)) {
            first = k;
        }
    }
    if (first) {
        *out = *first;
    }
    unlock();
    return first;
}
