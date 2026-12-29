/* The time kept for closed apps (muse_keep.c), over a clock, a flash and a boot the test drives. */
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

#include "esp_timer.h"

#define ESP_ERR_INVALID_STATE 0x103
#define ESP_FAIL (-1)

typedef struct { void (*callback)(void *); const char *name; } esp_timer_create_args_t;
typedef const esp_timer_create_args_t *esp_timer_handle_t;
static int64_t s_us, s_fires;
int64_t esp_timer_get_time(void) { return s_us; }
static int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{
    static esp_timer_create_args_t timer;
    timer = *args;
    *out = &timer;
    return 0;
}
static int esp_timer_stop(esp_timer_handle_t t) { (void)t; s_fires = 0; return 0; }
static int esp_timer_start_once(esp_timer_handle_t t, uint64_t us)
{
    (void)t;
    if (s_fires) return ESP_ERR_INVALID_STATE;   /* it runs already */
    s_fires = us ? s_us + (int64_t)us : -1;   /* -1: now */
    return 0;
}

#include "../components/muse/muse_keep.c"
#include "../components/muse/muse_tz.h"

static char s_flash[SLOTS][256];
static size_t s_size[SLOTS];
static int s_writes, s_wakes;
static bool s_flash_full;
static int s_summer_s, s_winter_s;   /* the zone's offset, and when it changes; both 0: UTC */
static int64_t s_spring, s_autumn;
static int64_t s_utc = 1800000000000LL;   /* at s_us 0 */
static bool s_clock = true;
static int s_look_us;   /* what a look at the clock takes; its milliseconds then don't turn with esp_timer's */

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t n)
{
    (void)h;
    if (s_flash_full) return ESP_FAIL;
    memcpy(s_flash[*key - '0'], v, n);
    s_size[*key - '0'] = n;
    s_writes++;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *v, size_t *n)
{
    (void)h;
    if (!s_size[*key - '0']) return ESP_ERR_NVS_NOT_FOUND;
    *n = s_size[*key - '0'];
    memcpy(v, s_flash[*key - '0'], *n);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; if (s_flash_full) return ESP_FAIL; s_size[*key - '0'] = 0; return ESP_OK; }
void muse_clock_get(int64_t *ms, int16_t *offset, uint8_t *flags)
{
    *offset = 0;
    *flags = 0;
    s_us += s_look_us;
    *ms = s_clock ? s_utc + (s_us + (s_look_us ? 500 : 0)) / 1000 : INT64_MIN;
}
bool muse_clock_local_at(int64_t utc, struct tm *out)
{
    time_t t = (time_t)(utc + (utc >= s_spring && utc < s_autumn ? s_summer_s : s_winter_s));
    gmtime_r(&t, out);
    return true;
}
static bool s_locked;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_locked; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)wait; assert(m && !s_locked); return s_locked = true; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { (void)m; assert(s_locked); s_locked = false; return pdTRUE; }
void muse_state_set_asleep(bool asleep) { assert(!asleep); s_wakes++; }

static void after(int s)
{
    int64_t until = s_us + s * 1000000LL;
    while (s_fires && s_fires <= until) {
        if (s_fires > 0) s_us = s_fires;
        s_fires = 0;
        on_timer(NULL);
    }
    s_us = until;
}

/* Off for that long, and on again. */
static void reboot(int off_s)
{
    s_utc += s_us / 1000 + off_s * 1000LL;
    s_us = s_fires = 0;
    memset(s_kept, 0, sizeof(s_kept));
    s_on_screen[0] = 0;
    muse_keep_start();
    after(0);
}

const char *esp_err_to_name(esp_err_t err) { (void)err; return ""; }

static int left(const char *app)
{
    muse_keep_t k;
    return muse_keep_get(app, &k) ? muse_keep_ms(&k) : -1;
}

static bool count(const char *app, int s) { return muse_keep_set(app, "Name", MUSE_KEEP_COUNTDOWN, s * 1000, "Done") == MUSE_KEEP_KEPT; }
static bool none(const char *app) { return muse_keep_set(app, "", MUSE_KEEP_NONE, 0, "") == MUSE_KEEP_KEPT; }
static const char *first(void)
{
    static muse_keep_t k;
    return muse_keep_first(&k) ? k.app : "";
}

/* ---- Alarms ---- */

enum { MON = 1, TUE = 2, WEEKDAYS = 31, EVERY = 127, HOUR = 3600 };
#define AT(h, m, days) (((h) * 60 + (m)) | (days) << 16 | 1 << 24)

/* The clock says that date and time in UTC. */
static void set_clock(int year, int month, int day, int hour, int minute)
{
    s_utc = (muse_tz_seconds(year, month, day) + hour * HOUR + minute * 60) * 1000 - s_us / 1000;
    muse_keep_clock_changed();
    after(0);
}
static bool alarms(int count, int32_t a, int32_t b)
{
    return muse_keep_set_alarms("alarm", "Alarm", (int32_t[]){ a, b, b }, count) == MUSE_KEEP_KEPT;
}
static bool on(int i)
{
    int32_t list[MUSE_KEEP_ALARMS];
    assert(muse_keep_alarms("alarm", list) > i);
    return list[i] >> 24;
}
/* Within `s` seconds an alarm rings, `in` seconds from now, and it is the one of that time of day. */
static bool rings(int in, int hour, int minute)
{
    muse_keep_t k;
    s_wakes = 0;
    after(in - 2);
    if (s_wakes || muse_keep_due(&k)) return false;
    s_us += 1000;   /* its milliseconds may turn later */
    after(2);
    return s_wakes == 1 && muse_keep_due(&k) && k.kind == MUSE_KEEP_ALARM && !strcmp(k.name, "Alarm") && k.rang == hour * 60 + minute &&
           !muse_keep_due(&k);
}
static bool quiet(int s)
{
    muse_keep_t k;
    s_wakes = 0;
    after(s);
    return !s_wakes && !muse_keep_due(&k);
}

static void ring_alarms(void)
{
    muse_keep_t k;
    int minute;
    s_look_us = 7;
    /* Monday 2027-03-01, 6:00. */
    set_clock(2027, 3, 1, 6, 0);
    assert(alarms(1, AT(7, 0, 0), 0) && !muse_keep_first(&k) && muse_keep_wake_in_s() >= HOUR - 1);
    assert(muse_keep_next_alarm(&minute) && minute == 7 * 60);
    assert(rings(HOUR, 7, 0) && on(0));
    muse_keep_seen("alarm");
    assert(!on(0) && !muse_keep_first(&k) && !muse_keep_next_alarm(&minute) && quiet(8 * DAY));
    puts("once");

    set_clock(2027, 3, 5, 6, 0);   /* Friday */
    assert(alarms(2, AT(7, 0, WEEKDAYS), AT(5, 30, TUE)));
    assert(rings(HOUR, 7, 0));
    muse_keep_seen("alarm");
    assert(!muse_keep_next_alarm(&minute));   /* more than a day away */
    assert(rings(3 * DAY, 7, 0));             /* Monday */
    muse_keep_seen("alarm");
    assert(rings(DAY - 90 * 60, 5, 30));
    muse_keep_seen("alarm");
    assert(rings(90 * 60, 7, 0) && on(0) && on(1));
    muse_keep_seen("alarm");
    alarms(1, AT(7, 0, MON), 0);
    assert(rings(6 * DAY, 7, 0));
    muse_keep_seen("alarm");
    assert(rings(7 * DAY, 7, 0));
    muse_keep_seen("alarm");
    assert(alarms(1, AT(7, 0, EVERY) & ~(1 << 24), 0) && quiet(2 * DAY));   /* switched off */
    puts("on its days");

    set_clock(2027, 3, 1, 6, 59);
    alarms(1, AT(7, 0, 0), 0);
    assert(rings(60, 7, 0));
    assert(muse_keep_first(&k) && k.kind == MUSE_KEEP_COUNTDOWN && (muse_keep_ms(&k) + 500) / 1000 == 600);   /* what Home shows meanwhile */
    assert(rings(600, 7, 0) && on(0));
    muse_keep_snooze("alarm");
    minute = 0;
    assert(muse_keep_next_alarm(&minute) && minute == 7 * 60 + 20);   /* 7:10 when it was snoozed */
    for (int i = 0; i < 3; i++) assert(rings(600, 7, 0));   /* all its tries again */
    assert(!on(0) && quiet(DAY));
    assert(muse_keep_first(&k) && !muse_keep_ms(&k) && !strcmp(k.text, "Alarm") && muse_keep_wake_in_s() == -1);
    muse_keep_on_screen("alarm");
    muse_keep_on_screen("");
    assert(!muse_keep_first(&k));
    set_clock(2027, 3, 1, 6, 59);
    alarms(2, AT(7, 0, 0), AT(9, 0, TUE));
    assert(rings(60, 7, 0) && rings(600, 7, 0) && rings(600, 7, 0));
    muse_keep_snooze("alarm");   /* the last try counts too */
    assert(on(0) && alarms(2, AT(7, 0, 0), AT(9, 30, TUE)) && rings(600, 7, 0));
    muse_keep_seen("alarm");
    puts("three tries, then it gives up");

    set_clock(2027, 3, 1, 6, 59);
    alarms(2, AT(7, 0, 0), AT(7, 5, EVERY));
    assert(rings(60, 7, 0) && rings(300, 7, 5) && !on(0) && on(1));   /* another takes the snoozed one's place */
    muse_keep_seen("alarm");
    assert(quiet(2 * HOUR));
    set_clock(2027, 3, 1, 6, 59);
    alarms(2, AT(7, 0, 0), AT(7, 5, EVERY));
    assert(rings(60, 7, 0));
    muse_keep_snooze("alarm");
    assert(rings(300, 7, 5) && !on(0));
    muse_keep_seen("alarm");
    assert(quiet(2 * HOUR - 60 * 6));
    set_clock(2027, 3, 1, 9, 5);
    alarms(2, AT(12, 0, 0), AT(12, 0, EVERY));   /* both at once ring once */
    assert(rings(3 * HOUR - 300, 12, 0));
    muse_keep_seen("alarm");
    assert(!on(0) && on(1) && quiet(2 * HOUR));
    /* A snooze that ends as another alarm is due: that one rings, once. */
    set_clock(2027, 3, 1, 6, 59);
    alarms(2, AT(7, 0, EVERY), AT(7, 10, EVERY));
    after(61);
    assert(muse_keep_due(&k) && k.rang == 7 * 60);
    s_kept[0].again = s_kept[0].from + 600;
    arm();
    after(601);
    assert(muse_keep_due(&k) && k.rang == 7 * 60 + 10);
    muse_keep_seen("alarm");
    assert(quiet(2 * HOUR));
    /* One that is off stays off, though it has the time of the one that is snoozed. */
    set_clock(2027, 3, 1, 6, 59);
    alarms(3, AT(7, 0, EVERY), AT(7, 0, 0) & ~(1 << 24));
    assert(rings(60, 7, 0) && rings(600, 7, 0) && rings(600, 7, 0));
    muse_keep_snooze("alarm");
    assert(on(0) && !on(1) && !on(2));
    muse_keep_seen("alarm");
    puts("one ring at a time");

    set_clock(2027, 3, 1, 6, 59);
    alarms(1, AT(7, 0, 0), 0);
    assert(rings(60, 7, 0) && alarms(1, AT(7, 0, 0) & ~(1 << 24), 0) && quiet(DAY));   /* turned off while snoozed */
    set_clock(2027, 3, 1, 7, 10);
    assert(alarms(1, AT(7, 0, EVERY), 0) && quiet(HOUR));   /* set after its time: not late, but tomorrow's */
    puts("an edit counts from now");

    /* Nobody asks what is due: a call shows, say. */
    set_clock(2027, 3, 1, 6, 59);
    alarms(1, AT(7, 0, 0), 0);
    s_wakes = 0;
    after(60 + 95);
    assert(s_wakes == 4 && muse_keep_wake_in_s() == 0 && muse_keep_first(&k) && !muse_keep_ms(&k) && muse_keep_due(&k));
    muse_keep_seen("alarm");
    puts("it waits, and wakes again");

    /* The open app doesn't ring by itself, as Timer does. */
    set_clock(2027, 3, 1, 6, 59);
    alarms(1, AT(7, 0, 0), 0);
    muse_keep_on_screen("alarm");
    assert(rings(60, 7, 0));
    muse_keep_on_screen("");
    muse_keep_seen("alarm");
    puts("also over its app");

    /* The clock is corrected: over the alarm, and back over one that rang. */
    set_clock(2027, 3, 1, 6, 58);
    alarms(1, AT(7, 0, EVERY), 0);
    s_utc += 180 * 1000;
    muse_keep_clock_changed();
    after(1);
    assert(muse_keep_due(&k));
    muse_keep_seen("alarm");
    s_utc -= 180 * 1000;
    muse_keep_clock_changed();
    assert(quiet(HOUR));
    set_clock(2028, 3, 1, 6, 0);   /* a wrong year, put right */
    alarms(1, AT(7, 0, EVERY), 0);
    set_clock(2027, 3, 1, 6, 0);
    assert(rings(HOUR, 7, 0));
    muse_keep_seen("alarm");
    puts("a corrected clock neither skips nor repeats one");

    set_clock(2027, 3, 1, 6, 50);
    alarms(1, AT(7, 0, EVERY), 0);
    reboot(20 * 60);
    after(1);
    assert(muse_keep_due(&k) && k.rang == 7 * 60);   /* 10 minutes late */
    reboot(60);
    assert(rings(540, 7, 0));                     /* snoozed through a restart */
    muse_keep_seen("alarm");
    reboot(DAY + HOUR);
    after(1);
    assert(!muse_keep_due(&k) && muse_keep_first(&k) && !muse_keep_ms(&k));   /* an hour late: Home says so */
    set_clock(2027, 3, 1, 6, 50);
    alarms(2, AT(7, 0, 0), AT(7, 20, 0));
    reboot(45 * 60);
    after(1);
    assert(muse_keep_due(&k) && k.rang == 7 * 60 + 20 && !on(0));   /* 7:00 is too late, 7:20 isn't */
    muse_keep_seen("alarm");
    set_clock(2027, 3, 1, 6, 50);
    alarms(2, AT(7, 0, 0), AT(8, 0, EVERY));
    s_writes = 0;
    reboot(400 * DAY);
    after(1);
    assert(!muse_keep_due(&k) && !on(0) && on(1) && s_writes == 1);
    muse_keep_on_screen("alarm");
    muse_keep_on_screen("");
    assert(quiet(HOUR));
    set_clock(2027, 3, 1, 6, 59);
    alarms(2, AT(7, 0, 0), AT(7, 1, 0));
    after(180);   /* a call goes on until 7:02 */
    assert(muse_keep_due(&k) && k.rang == 7 * 60 && muse_keep_due(&k) && k.rang == 7 * 60 + 1 && !muse_keep_due(&k));
    muse_keep_seen("alarm");
    assert(!on(0) && !on(1));
    /* The clock is put back just before the look at what is due. */
    set_clock(2027, 3, 1, 6, 59);
    alarms(1, AT(7, 0, EVERY), 0);
    after(61);
    s_utc -= 600 * 1000;
    assert(!muse_keep_due(&k));
    muse_keep_forget();
    puts("through a restart");

    /* A record of 1.13: a countdown, without what came for alarms. */
    assert(count("a", 600));
    s_size[0] = offsetof(muse_keep_t, from);
    reboot(100);
    assert((left("a") + 500) / 1000 == 500);
    muse_keep_forget();
    puts("an older record");

    /* The clock isn't known: the list is there, and counts from when it is. */
    s_clock = false;
    assert(alarms(1, AT(7, 0, EVERY), 0) && on(0) && muse_keep_wake_in_s() == -1);
    reboot(0);
    assert(on(0) && quiet(DAY));
    s_clock = true;
    set_clock(2027, 3, 1, 6, 0);
    assert(rings(HOUR, 7, 0));
    muse_keep_forget();
    puts("kept without a clock");

    /* New York: 2:00 becomes 3:00 on March 14 and 1:00 on November 7. */
    s_winter_s = -5 * HOUR;
    s_summer_s = -4 * HOUR;
    s_spring = muse_tz_seconds(2027, 3, 14) + 7 * HOUR;
    s_autumn = muse_tz_seconds(2027, 11, 7) + 6 * HOUR;
    set_clock(2027, 3, 14, 4, 0);   /* 23:00 there */
    alarms(2, AT(7, 0, EVERY), AT(2, 30, 0));
    assert(rings(4 * HOUR - 30 * 60, 2, 30));   /* there is no 2:30: at 3:30 */
    muse_keep_seen("alarm");
    assert(rings(3 * HOUR + 30 * 60, 7, 0));
    muse_keep_seen("alarm");
    assert(rings(DAY, 7, 0));
    muse_keep_seen("alarm");
    set_clock(2027, 11, 7, 4, 0);   /* midnight there */
    alarms(2, AT(7, 0, EVERY), AT(1, 30, EVERY));
    assert(rings(90 * 60, 1, 30));
    muse_keep_seen("alarm");
    assert(rings(6 * HOUR + 30 * 60, 7, 0));   /* not at the second 1:30 */
    s_spring = s_autumn = 0;
    s_winter_s = 0;
    muse_keep_forget();
    puts("daylight saving");

    assert(alarms(1, AT(7, 0, EVERY), 0) && none("alarm") && !muse_keep_alarms("alarm", (int32_t[MUSE_KEEP_ALARMS]){ 0 }));
    int32_t midnight = AT(0, 0, EVERY), wrong = AT(24, 0, 0);   /* midnight, once and off, is 0: still an alarm */
    assert(muse_keep_alarms_valid(&midnight, 1) && !muse_keep_alarms_valid(&wrong, 1));
    assert(!muse_keep_alarms_valid(&midnight, MUSE_KEEP_ALARMS + 1) && !muse_keep_alarms_valid(&midnight, -1));
    int32_t kept[MUSE_KEEP_ALARMS];
    assert(alarms(2, 0, midnight) && muse_keep_alarms("alarm", kept) == 2 && !kept[0] && kept[1] == midnight);
    assert(alarms(0, 0, 0) && !muse_keep_alarms("alarm", kept));
    /* The flash takes no more: what was there stays, and the app hears of it. */
    assert(alarms(1, AT(7, 0, EVERY), 0));
    s_flash_full = true;
    assert(muse_keep_set_alarms("alarm", "Alarm", &(int32_t){ AT(8, 0, EVERY) }, 1) == MUSE_KEEP_NOT_SAVED);
    assert(muse_keep_set_alarms("alarm", "Alarm", kept, 0) == MUSE_KEEP_NOT_SAVED);
    s_flash_full = false;
    assert(muse_keep_alarms("alarm", kept) == 1 && kept[0] == AT(7, 0, EVERY));
    muse_keep_forget();
    /* Nor does a start that a restart would lose. A stop is a stop, saved or not. */
    muse_keep_t timer;
    assert(count("a", 60));
    s_flash_full = true;
    assert(muse_keep_set("b", "Name", MUSE_KEEP_COUNTDOWN, 9000, "Done") == MUSE_KEEP_NOT_SAVED && !muse_keep_get("b", &timer));
    assert(muse_keep_set("a", "Name", MUSE_KEEP_COUNTDOWN, 9000, "Done") == MUSE_KEEP_NOT_SAVED);
    assert(muse_keep_get("a", &timer) && muse_keep_ms(&timer) > 50000);
    assert(none("a") && !muse_keep_get("a", &timer));
    s_flash_full = false;
    muse_keep_forget();
    puts("removed with its app, and checked");
}

int main(void)
{
    /* A start that finishes an unpairing forgets them before muse_keep_start. */
    muse_keep_t last = {.kind = MUSE_KEEP_ALARM, .app = "alarm"};
    assert(!nvs_set_blob(1, "0", &last, sizeof(last)));
    muse_keep_forget();
    assert(!s_size[0]);
    muse_keep_t k;
    muse_keep_start();
    assert(!muse_keep_first(&k) && !muse_keep_due(&k) && left("a") == -1);
    assert(muse_keep_wake_in_s() == -1);

    /* A countdown wakes the charm at its end, rings once, and stays until it's seen, then until the app takes it. */
    assert(count("a", 60) && left("a") == 60000);
    assert(count("b", 45) && muse_keep_wake_in_s() == 45);
    assert(none("b") && muse_keep_wake_in_s() == 60);
    after(59);
    assert(left("a") == 1000 && !s_wakes && !muse_keep_due(&k));
    after(2);
    assert(s_wakes == 1 && left("a") == 0);
    assert(muse_keep_wake_in_s() == 0);
    assert(muse_keep_due(&k) && !strcmp(k.app, "a") && !strcmp(k.name, "Name") && !strcmp(k.text, "Done"));
    assert(muse_keep_wake_in_s() == -1);
    assert(!muse_keep_due(&k) && !strcmp(first(), "a"));
    muse_keep_seen("a");
    assert(!muse_keep_first(&k) && left("a") == 0);
    reboot(5);
    assert(!muse_keep_due(&k) && !muse_keep_first(&k) && left("a") == 0);   /* seen before the restart */
    assert(none("a") && left("a") == -1);
    puts("a countdown rings once");

    /* On the screen, the app says so itself; closed before it did, the charm does. The next one still wakes it. */
    s_wakes = 0;
    muse_keep_on_screen("a");
    assert(count("a", 10) && count("b", 20));
    after(11);
    assert(s_wakes == 1 && !muse_keep_due(&k));
    after(10);
    assert(s_wakes == 2 && muse_keep_due(&k) && !strcmp(k.app, "b"));
    muse_keep_on_screen("");
    assert(muse_keep_due(&k) && !strcmp(k.app, "a"));
    muse_keep_forget();
    assert(!muse_keep_first(&k) && !s_fires);
    puts("the open app speaks for itself");

    /* Each one wakes the charm, also when nothing asked what's due in between. */
    s_wakes = 0;
    assert(count("a", 10) && count("b", 20));
    after(30);
    assert(s_wakes == 2);
    muse_keep_forget();
    puts("no wake-up is lost");

    /* What Home shows: over, then the next to end, then a stopwatch. One for each app, four in all. */
    assert(!muse_keep_set("w", "", MUSE_KEEP_STOPWATCH, 5000, "") && !strcmp(first(), "w"));
    assert(count("a", 100) && count("b", 50) && !strcmp(first(), "b"));
    assert(count("b", 200) && !strcmp(first(), "a"));
    assert(count("c", 300) && !count("d", 1) && none("d") && left("d") == -1);
    after(101);
    assert(!strcmp(first(), "a") && left("w") == 106000);
    assert(none("a") && !strcmp(first(), "b") && count("d", 1));
    muse_keep_forget();
    puts("one for each app, the most urgent first");

    /* Through a restart, one write a change; the clock set by hand moves nothing. */
    s_writes = 0;
    assert(count("a", 600) && !muse_keep_set("w", "", MUSE_KEEP_STOPWATCH, 0, ""));
    after(100);
    assert(left("a") == 500000 && left("w") == 100000 && s_writes == 2);
    s_utc += 3600000;
    assert((left("a") + 500) / 1000 == 500);
    s_utc -= 3600000;
    s_clock = false;
    reboot(100);
    assert(left("a") == -1 && !muse_keep_first(&k) && !s_fires);   /* until the clock is known */
    assert(muse_keep_wake_in_s() == 0);
    after(10);
    s_clock = true;
    assert(!strcmp(first(), "a") && left("a") == 390000 && left("w") == 210000 && s_fires == s_us + 390000000LL);
    reboot(1000);
    assert(muse_keep_due(&k) && !strcmp(k.app, "a"));   /* over while it was off */
    muse_keep_forget();
    reboot(0);
    assert(!muse_keep_first(&k));
    puts("a restart keeps the time");

    /* Without a clock there's nothing to go on from: not kept, rather than wrong. */
    s_clock = false;
    assert(count("a", 60) && left("a") == 60000);
    s_clock = true;
    reboot(1);
    assert(left("a") == -1);
    puts("no clock, no guess");
    muse_keep_forget();
    ring_alarms();
    return 0;
}
