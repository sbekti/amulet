/* The time kept for closed apps (muse_keep.c), over a clock, a flash and a boot the test drives. */
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"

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
static int esp_timer_start_once(esp_timer_handle_t t, uint64_t us) { (void)t; s_fires = s_us + (int64_t)us; return 0; }

#include "../components/muse/muse_keep.c"

static char s_flash[SLOTS][256];
static size_t s_size[SLOTS];
static int s_writes, s_wakes;
static int64_t s_utc = 1800000000000LL;   /* at s_us 0 */
static bool s_clock = true;

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t n)
{
    (void)h;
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
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; s_size[*key - '0'] = 0; return ESP_OK; }
void muse_clock_get(int64_t *ms, int16_t *offset, uint8_t *flags)
{
    *offset = 0;
    *flags = 0;
    *ms = s_clock ? s_utc + s_us / 1000 : INT64_MIN;
}
static bool s_locked;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_locked; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)m, (void)wait; assert(!s_locked); return s_locked = true; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { (void)m; assert(s_locked); s_locked = false; return pdTRUE; }
void muse_state_set_asleep(bool asleep) { assert(!asleep); s_wakes++; }

static void after(int s)
{
    int64_t until = s_us + s * 1000000LL;
    while (s_fires && s_fires <= until) {
        s_us = s_fires;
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
}

const char *esp_err_to_name(esp_err_t err) { (void)err; return ""; }

static int left(const char *app)
{
    muse_keep_t k;
    return muse_keep_get(app, &k) ? muse_keep_ms(&k) : -1;
}

static bool count(const char *app, int s) { return muse_keep_set(app, "Name", MUSE_KEEP_COUNTDOWN, s * 1000, "Done"); }
static bool none(const char *app) { return muse_keep_set(app, "", MUSE_KEEP_NONE, 0, ""); }
static const char *first(void)
{
    static muse_keep_t k;
    return muse_keep_first(&k) ? k.app : "";
}

int main(void)
{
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
    assert(muse_keep_set("w", "", MUSE_KEEP_STOPWATCH, 5000, "") && !strcmp(first(), "w"));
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
    assert(count("a", 600) && muse_keep_set("w", "", MUSE_KEEP_STOPWATCH, 0, ""));
    after(100);
    assert(left("a") == 500000 && left("w") == 100000 && s_writes == 2);
    s_utc += 3600000;
    assert(left("a") == 500000);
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
    return 0;
}
