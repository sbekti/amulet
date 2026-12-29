#include "muse_keep.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "muse_clock.h"
#include "muse_recorder.h"
#include "muse_state.h"
#include "muse_tz.h"

#define NVS_NS "muse_keep"   /* a key for each slot, so a change writes only its own */
#define SLOTS 4

enum { RUNNING, RUNG, SEEN };

enum { MINUTE = 60, DAY = 24 * 60 * MINUTE };
enum { SNOOZE_S = 10 * MINUTE, TRIES = 3, LATE_S = 30 * MINUTE };   /* later than that, after a restart: only Home says so */
#define WAITING_S 30   /* due, but something keeps it from ringing: the charm wakes again */
#define ALARM_MINUTE(alarm) ((alarm) & 0xffff)
#define ALARM_DAYS(alarm) ((alarm) >> 16 & 0x7f)
#define ALARM_ON (1 << 24)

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

static esp_err_t save(int slot)
{
    muse_keep_t k = s_kept[slot];
    char key[2] = { (char)('0' + slot), 0 };
    int64_t base;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        if (k.kind == MUSE_KEEP_ALARM || (k.kind != MUSE_KEEP_NONE && utc_base(&base))) {
            if (k.kind != MUSE_KEEP_ALARM) {
                k.at = base + k.at / 1000;
                k.utc = true;
            }
            err = nvs_set_blob(h, key, &k, sizeof(k));
        } else {
            err = nvs_erase_key(h, key);
            if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        }
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) ESP_LOGW("keep", "%s's time isn't saved: %s", k.app, esp_err_to_name(err));
    return err;
}

/* ---- Alarms ---- */

/* The time of day there, as Unix seconds that would show it in UTC. */
static int64_t local(int64_t utc)
{
    struct tm tm;
    return muse_clock_local_at(utc, &tm) ? muse_tz_seconds(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) + tm.tm_hour * 3600 +
                                           tm.tm_min * MINUTE + tm.tm_sec
                                         : utc;
}

/* When it's `time` there, as local() has it. A time that daylight saving skips comes as much later. */
static int64_t utc_of(int64_t time, int64_t near)
{
    int64_t guess = time - (local(near) - near), utc = time - (local(guess) - guess);
    return local(utc) == time || utc > guess ? utc : guess;
}

/* The one that rang last, if it rings only once. */
static bool was_once(const muse_keep_t *k, int32_t alarm) { return ALARM_MINUTE(alarm) == k->rang && !ALARM_DAYS(alarm); }

/* The first alarm after k->from; 0: none. */
static int64_t next_alarm(const muse_keep_t *k, int *minute)
{
    int64_t next = 0, today = local(k->from) / DAY;
    for (int i = 0; i < MUSE_KEEP_ALARMS; i++) {
        int32_t alarm = k->alarms[i];
        if (!(alarm & ALARM_ON) || (k->again && was_once(k, alarm))) continue;
        for (int day = 0; day <= 7; day++) {
            int weekday = (int)((today + day + 3) % 7);   /* 0: Monday. 1970 began on a Thursday */
            if (ALARM_DAYS(alarm) && !(ALARM_DAYS(alarm) >> weekday & 1)) continue;
            int64_t utc = utc_of((today + day) * DAY + ALARM_MINUTE(alarm) * MINUTE, k->from);
            if (utc <= k->from) continue;
            if (!next || utc < next) {
                next = utc;
                *minute = ALARM_MINUTE(alarm);
            }
            break;
        }
    }
    return next;
}

/* The next to ring, an alarm or a snoozed one, in UTC; 0: none. */
static int64_t next_ring(muse_keep_t *k, int64_t now, int *minute)
{
    if (!k->from || k->from > now + 3600) k->from = now;   /* set before the clock was known, or while it was wrong */
    if (k->again > now + SNOOZE_S) k->again = now + SNOOZE_S;
    int64_t utc = next_alarm(k, minute);
    if (k->again && (!utc || k->again < utc)) {
        utc = k->again;
        *minute = k->rang;
    }
    return utc;
}

/* It was stopped, given up, or another one rings now. */
static void end_alarm(muse_keep_t *k)
{
    k->ended = 0;
    for (int i = 0; (k->tries || k->again) && i < MUSE_KEEP_ALARMS; i++) {
        if (!was_once(k, k->alarms[i]) || !(k->alarms[i] & ALARM_ON)) continue;
        k->alarms[i] &= ~ALARM_ON;
        k->ended |= 1 << i;
    }
    k->again = 0;
    k->tries = 0;
}

/* Notes the alarm that is due since utc, before anyone hears it. False: it's too late for it to ring. */
static bool ring_alarm(muse_keep_t *k, int64_t utc, int64_t now, int minute)
{
    bool late = now - utc > LATE_S;
    if (utc != k->again || minute != k->rang) {   /* another alarm, not the snoozed one's turn */
        end_alarm(k);
        k->rang = (int16_t)minute;
        k->from = utc;
    }
    k->tries = late ? TRIES : k->tries + 1;
    if (k->tries < TRIES) {
        k->again = now + SNOOZE_S;
    } else {
        end_alarm(k);
        k->tries = TRIES;   /* nobody answered: Home says so */
        if (now - k->from > DAY) k->from = now - DAY;   /* each has its time in the last day: enough to look at */
    }
    return !late;
}

/* ---- */

/* When a countdown ends or an alarm rings, as arm() left it; 0: neither. */
static int64_t ends_at(const muse_keep_t *k)
{
    return k->kind == MUSE_KEEP_ALARM || (k->kind == MUSE_KEEP_COUNTDOWN && !k->utc) ? k->at : 0;
}

/* Wakes the charm for the next countdown to end or alarm to ring, after anything about them or the clock changed. True: one is due
 * now. */
static bool arm(void)
{
    esp_timer_stop(s_timer);   /* first: if the clock changes meanwhile, that starts it, and it isn't started here */
    int64_t base, now = esp_timer_get_time(), next = 0;
    bool due = false, known = utc_base(&base);
    for (int i = 0; i < SLOTS; i++) {
        muse_keep_t *k = &s_kept[i];
        int minute;
        if (k->kind == MUSE_KEEP_ALARM) {
            int64_t utc = known ? next_ring(k, (base + now / 1000) / 1000, &minute) : 0;
            k->at = utc ? (utc * 1000 - base) * 1000 : 0;
        }
        int64_t at = ends_at(k);
        if (at && at <= now && k->state == RUNNING) due = true;
        if (at && at <= now && k->kind == MUSE_KEEP_ALARM) at = now + WAITING_S * 1000000LL;
        if (at > now && (!next || at < next)) next = at;
    }
    if (next) {
        esp_timer_start_once(s_timer, (uint64_t)(next - now));
    }
    return due;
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
    if (xSemaphoreTake(s_lock, 0)) {
        bool due = arm();
        unlock();
        if (due) muse_state_set_asleep(false);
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
            if (nvs_get_blob(h, key, &s_kept[i], &n) != ESP_OK || (n != sizeof(s_kept[i]) && n != offsetof(muse_keep_t, from))) {
                memset(&s_kept[i], 0, sizeof(s_kept[i]));
            }
        }
        nvs_close(h);
    }
    s_lock = xSemaphoreCreateMutex();
    assert(s_lock);
    muse_keep_clock_changed();
}

void muse_keep_clock_changed(void)
{
    if (!s_lock) return;
    do {
        esp_timer_stop(s_timer);
    } while (esp_timer_start_once(s_timer, 0) == ESP_ERR_INVALID_STATE);   /* arm() started it in between */
}

/* That app's slot, or a free one; NULL: there is none. */
static muse_keep_t *find_or_add(const char *app)
{
    muse_keep_t *k = find(app);
    for (int i = 0; !k && i < SLOTS; i++) {
        if (s_kept[i].kind == MUSE_KEEP_NONE) {
            k = &s_kept[i];
        }
    }
    return k;
}

muse_keep_result_t muse_keep_set(const char *app, const char *name, muse_keep_kind_t kind, int32_t ms, const char *text)
{
    lock();
    muse_keep_t *k = kind == MUSE_KEEP_NONE ? find(app) : find_or_add(app);
    muse_keep_result_t result = k || kind == MUSE_KEEP_NONE ? MUSE_KEEP_KEPT : MUSE_KEEP_NO_ROOM;
    if (k) {
        muse_keep_t before = *k;
        int64_t now = esp_timer_get_time(), us = ms * 1000LL;
        memset(k, 0, sizeof(*k));
        k->kind = kind;
        if (kind != MUSE_KEEP_NONE) {
            k->at = kind == MUSE_KEEP_COUNTDOWN ? now + us : now - us;
            snprintf(k->app, sizeof(k->app), "%s", app);
            snprintf(k->name, sizeof(k->name), "%s", name);
            snprintf(k->text, sizeof(k->text), "%s", text);
        }
        if (save(k - s_kept) != ESP_OK && kind != MUSE_KEEP_NONE) {
            *k = before;
            result = MUSE_KEEP_NOT_SAVED;
        }
        arm();
    }
    unlock();
    return result;
}

bool muse_keep_alarms_valid(const int32_t *alarms, int count)
{
    if (count < 0 || count > MUSE_KEEP_ALARMS) return false;
    for (int i = 0; i < count; i++) {
        if (alarms[i] & ~(ALARM_ON | 0x7fffff) || ALARM_MINUTE(alarms[i]) >= 24 * 60) return false;
    }
    return true;
}

muse_keep_result_t muse_keep_set_alarms(const char *app, const char *name, const int32_t *alarms, int count)
{
    lock();
    muse_keep_t *k = count ? find_or_add(app) : find(app);
    muse_keep_result_t result = count ? MUSE_KEEP_NO_ROOM : MUSE_KEEP_KEPT;
    if (k) {
        muse_keep_t before = *k;
        int64_t base;
        bool rang = false;   /* the snoozed one is still there, and on */
        if (k->kind != MUSE_KEEP_ALARM) memset(k, 0, sizeof(*k));
        k->kind = count ? MUSE_KEEP_ALARM : MUSE_KEEP_NONE;
        snprintf(k->app, sizeof(k->app), "%s", app);
        snprintf(k->name, sizeof(k->name), "%s", name);
        snprintf(k->text, sizeof(k->text), "%s", name);
        memset(k->alarms, 0, sizeof(k->alarms));
        memcpy(k->alarms, alarms, count * sizeof(*alarms));
        k->count = (uint8_t)count;
        for (int i = 0; i < count; i++) rang |= (alarms[i] & ALARM_ON) && ALARM_MINUTE(alarms[i]) == k->rang;
        if (!rang) k->again = k->tries = 0;
        k->ended = 0;
        k->from = utc_base(&base) ? (base + esp_timer_get_time() / 1000) / 1000 : 0;
        result = save(k - s_kept) == ESP_OK ? MUSE_KEEP_KEPT : MUSE_KEEP_NOT_SAVED;
        if (result != MUSE_KEEP_KEPT) *k = before;
        arm();
    }
    unlock();
    return result;
}

int muse_keep_alarms(const char *app, int32_t out[MUSE_KEEP_ALARMS])
{
    int count = 0;
    lock();
    const muse_keep_t *k = find(app);
    if (k && k->kind == MUSE_KEEP_ALARM) {
        count = k->count <= MUSE_KEEP_ALARMS ? k->count : MUSE_KEEP_ALARMS;
        memcpy(out, k->alarms, count * sizeof(*out));
    }
    unlock();
    return count;
}

bool muse_keep_next_alarm(int *minute)
{
    int64_t base, now = esp_timer_get_time(), next = 0;
    lock();
    for (int i = 0; i < SLOTS; i++) {
        muse_keep_t *k = &s_kept[i];
        if (k->kind == MUSE_KEEP_ALARM && k->at && k->at < now + DAY * 1000000LL && (!next || k->at < next) && utc_base(&base)) {
            next = k->at;
            *minute = (int)(local(next_ring(k, (base + now / 1000) / 1000, minute)) % DAY / MINUTE);   /* a snoozed one's too */
        }
    }
    unlock();
    return next;
}

void muse_keep_forget(void)
{
    bool started = s_lock;   /* not in a start that finishes an unpairing: that comes before muse_keep_start */
    if (started) lock();
    memset(s_kept, 0, sizeof(s_kept));
    for (int i = 0; i < SLOTS; i++) {
        save(i);
    }
    if (!started) return;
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
    muse_keep_t *k = find(app);
    if (k && k->kind == MUSE_KEEP_ALARM && k->tries && !k->again) {   /* it says which alarms there are */
        k->tries = 0;
        save(k - s_kept);
    }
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
        int64_t base;
        if (k->kind == MUSE_KEEP_ALARM && k->at && k->at <= now && utc_base(&base)) {
            int64_t utc_now = (base + now / 1000) / 1000, utc;
            int minute;
            bool noted = false;
            while (!due && (utc = next_ring(k, utc_now, &minute)) && utc <= utc_now) {
                due = ring_alarm(k, utc, utc_now, minute);
                noted = true;
            }
            if (noted) save(i);
            arm();
            if (due) *out = *k;
            continue;
        }
        due = k->kind == MUSE_KEEP_COUNTDOWN && k->state == RUNNING && !k->utc && now >= k->at &&
              (strcmp(k->app, s_on_screen) || muse_recorder_on());   /* an app can't make a sound then */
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
        if (k->kind == MUSE_KEEP_ALARM) end_alarm(k);
        else k->state = SEEN;
        save(k - s_kept);
        arm();
    }
    unlock();
}

void muse_keep_snooze(const char *app)
{
    int64_t base;
    lock();
    muse_keep_t *k = find(app);
    if (k && utc_base(&base)) {
        k->again = (base + esp_timer_get_time() / 1000) / 1000 + SNOOZE_S;
        k->tries = 0;
        for (int i = 0; i < MUSE_KEEP_ALARMS; i++) {
            if (k->ended >> i & 1) k->alarms[i] |= ALARM_ON;   /* by the last try */
        }
        k->ended = 0;
        save(k - s_kept);
        arm();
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
        int64_t at = ends_at(k);
        if (k->kind == MUSE_KEEP_ALARM ? !at : k->kind != MUSE_KEEP_COUNTDOWN || k->state != RUNNING) continue;
        int left = at <= now ? 0 : (int)((at - now) / 1000000);
        if (seconds < 0 || left < seconds) seconds = left;
    }
    unlock();
    return seconds;
}

bool muse_keep_first(muse_keep_t *out)
{
    bool found = false;
    lock();
    settle();
    int64_t now = esp_timer_get_time();
    for (int i = 0; i < SLOTS; i++) {
        muse_keep_t k = s_kept[i];
        if (k.kind == MUSE_KEEP_NONE || k.utc || k.state == SEEN) {
            continue;
        }
        if (k.kind == MUSE_KEEP_ALARM) {   /* Home shows a snoozed one as a countdown to its next ring, and a missed one as over */
            bool over = k.at && k.at <= now;
            if (!over && !k.again && !k.tries) continue;
            k.kind = MUSE_KEEP_COUNTDOWN;
            if (over || !k.again) k.at = now;
        }
        /* The kinds are in order, and a countdown that's over ended before any still to end. */
        if (!found || k.kind < out->kind || (k.kind == out->kind && k.at < out->at)) {
            *out = k;
            found = true;
        }
    }
    unlock();
    return found;
}
