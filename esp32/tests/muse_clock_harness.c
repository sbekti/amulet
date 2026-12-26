/* muse_clock.c (clock.inc, cut out by test_muse_clock.py): when a face may show the time. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "muse_clock.h"
#include "muse_tz.h"

#define RTC_NOINIT_ATTR
#define ESP_LOGI(tag, ...) ((void)(tag), (void)printf(__VA_ARGS__))
#define ESP_LOGW ESP_LOGI
#define MUSE_CLOCK_NS "muse_clock"
#define MUSE_CLOCK_KEY_OFFSET "off"
typedef int portMUX_TYPE, esp_err_t, nvs_handle_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
enum { ESP_OK, ESP_FAIL };
enum { NVS_READONLY, NVS_READWRITE };

/* NVS: every value as text. */
static struct { char key[16], value[48]; } nvs[16];
static char *nvs_slot(const char *k, bool add)
{
    for (int i = 0; i < 16; i++) {
        if (!strcmp(nvs[i].key, k)) return nvs[i].value;
        if (!nvs[i].key[0]) return add ? (snprintf(nvs[i].key, sizeof(nvs[i].key), "%s", k), nvs[i].value) : NULL;
    }
    return NULL;
}
static esp_err_t get_int(const char *k, int *v) { char *s = nvs_slot(k, false); return s ? (*v = atoi(s), ESP_OK) : ESP_FAIL; }
static esp_err_t set_int(const char *k, int v) { snprintf(nvs_slot(k, true), 48, "%d", v); return ESP_OK; }
static esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) { (void)ns; (void)mode; *h = 1; return ESP_OK; }
static esp_err_t nvs_get_i16(nvs_handle_t h, const char *k, int16_t *v)
{ int i; (void)h; return get_int(k, &i) ? ESP_FAIL : (*v = (int16_t)i, ESP_OK); }
static esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v)
{ int i; (void)h; return get_int(k, &i) ? ESP_FAIL : (*v = (uint8_t)i, ESP_OK); }
static esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n)
{ char *s = nvs_slot(k, false); (void)h; return s ? (snprintf(v, *n, "%s", s), ESP_OK) : ESP_FAIL; }
static esp_err_t nvs_set_i16(nvs_handle_t h, const char *k, int16_t v) { (void)h; return set_int(k, v); }
static esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; return set_int(k, v); }
static esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v)
{ (void)h; snprintf(nvs_slot(k, true), 48, "%s", v); return ESP_OK; }
static esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
static void nvs_close(nvs_handle_t h) { (void)h; }

static struct timeval now;
static int fake_settimeofday(const struct timeval *tv, const void *tz) { (void)tz; now = *tv; return 0; }
static int fake_gettimeofday(struct timeval *tv, void *tz) { (void)tz; *tv = now; return 0; }
#define settimeofday fake_settimeofday
#define gettimeofday fake_gettimeofday

static int64_t chip = -1;   /* -1: its power was lost */
static esp_err_t clock_read(int64_t *utc) { *utc = chip; return chip < 0 ? ESP_FAIL : ESP_OK; }
static esp_err_t clock_write(int64_t utc) { chip = utc; return ESP_OK; }
static const struct { esp_err_t (*clock_read)(int64_t *); esp_err_t (*clock_write)(int64_t); } board = { clock_read, clock_write },
    *muse_board = &board;

typedef struct { void (*sync_cb)(struct timeval *); bool wait_for_sync; const char *server; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(s) { .wait_for_sync = true, .server = (s) }
static esp_sntp_config_t sntp;
static bool ntp_running;
static esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c) { assert(!ntp_running); sntp = *c; ntp_running = true; return ESP_OK; }
static void esp_netif_sntp_deinit(void) { assert(ntp_running); ntp_running = false; }
static const char *esp_err_to_name(esp_err_t e) { (void)e; return "error"; }

#include "clock.inc"

#define NOON 1797854400LL   /* 2026-12-21 12:00:00 UTC */
#define JULY 1783080000LL   /* 2026-07-03 12:00:00 UTC */

static void network_time(int64_t t)
{
    now = (struct timeval){ .tv_sec = (time_t)t };
    sntp.sync_cb(&now);
}

static void restart(bool power_lost)
{
    s_loaded = s_zone_known = s_network_ready = s_ntp_running = ntp_running = false;
    s_offset = s_saved_offset = 0;
    s_flags = s_saved_flags = 0;
    s_automatic = s_auto_zone = true;
    s_sync_from = MUSE_CLOCK_SYNC_BOTH;
    s_hour_style = HOUR_STYLE_PHONE;
    s_zone = -1;
    s_synced_at = 0;
    if (power_lost) {
        s_synced = 0;
        now = (struct timeval){ 0 };
    }
    muse_clock_init();
    muse_clock_start_ntp();
}

static int hour(void)
{
    struct tm tm;
    return muse_clock_local(&tm) ? tm.tm_hour : -1;
}

static void factory(void)
{
    memset(nvs, 0, sizeof(nvs));
    chip = -1;
    restart(true);
}

static void test_zone_is_never_guessed(void)
{
    factory();
    assert(hour() < 0);
    network_time(NOON);
    assert(hour() < 0);   /* not UTC */
    muse_clock_set(NOON * 1000, true, -300, true, 0, false);
    assert(hour() == 7);
    network_time(NOON + 3600);
    assert(hour() == 8);
    restart(false);       /* an unproven phone's zone isn't kept */
    assert(hour() < 0);
    muse_clock_set(NOON * 1000, true, -300, true, 1, true);
    restart(false);
    assert(hour() == 7 && muse_clock_24h());
    muse_clock_forget_owner();
    assert(hour() < 0 && !muse_clock_24h());
}

static void test_chosen_zone(void)
{
    factory();
    network_time(NOON);
    muse_clock_set_zone(muse_tz_find("America/New_York"));
    assert(hour() == 7 && muse_clock_auto_zone() && !muse_clock_zone_from_phone());
    network_time(JULY);
    assert(hour() == 8);   /* daylight saving */
    restart(false);
    assert(hour() == 8);
    /* Travelling: the phone's zone while it's known. */
    muse_clock_set(JULY * 1000, true, 540, false, 0, false);
    assert(hour() == 21 && muse_clock_zone_from_phone());
    /* A choice that differs from the phone's wins, and stays. */
    muse_clock_set_zone(muse_tz_find("Europe/London"));
    assert(hour() == 13 && !muse_clock_auto_zone());
    muse_clock_set(JULY * 1000, true, 540, false, 0, false);
    assert(hour() == 13);
    muse_clock_set_auto_zone(true);
    assert(hour() == 21);
}

/* The phone is away while daylight saving begins: a chosen zone that agreed with it goes on by its own rule. */
static void test_phone_away(void)
{
    enum { BEFORE = 1804993200, AFTER = BEFORE + 6 * 3600 };   /* New York, 2027-03-13 22:00 and 2027-03-14 05:00 */
    struct tm tm;
    factory();
    muse_clock_set(BEFORE * 1000LL, true, -300, false, 0, false);
    muse_clock_set_zone(muse_tz_find("America/New_York"));
    assert(hour() == 22 && muse_clock_auto_zone());
    assert(muse_clock_local_at(AFTER, &tm) && tm.tm_hour == 5);
    network_time(AFTER);
    assert(hour() == 5);
    muse_clock_set(BEFORE * 1000LL, true, -300, false, 0, true);
    restart(false);   /* in between */
    network_time(AFTER);
    assert(hour() == 5);
    muse_clock_set(AFTER * 1000LL, true, -240, false, 0, false);
    assert(hour() == 5);
    muse_clock_set(AFTER * 1000LL, true, -300, false, 0, false);   /* now in Chicago */
    assert(hour() == 4);
}

static void test_sync_from(void)
{
    factory();
    muse_clock_set_zone(muse_tz_find("America/New_York"));
    assert(muse_clock_sync_from() == MUSE_CLOCK_SYNC_BOTH && ntp_running && !muse_clock_synced_at());
    network_time(NOON);
    assert(muse_clock_synced_at() == NOON);
    muse_clock_set((NOON + 60) * 1000, true, -300, false, 0, false);
    assert(now.tv_sec == NOON + 60 && muse_clock_synced_at() == NOON + 60);
    muse_clock_set_sync_from(MUSE_CLOCK_SYNC_NTP);
    muse_clock_set(JULY * 1000, true, -300, false, 0, false);
    assert(ntp_running && now.tv_sec == NOON + 60);   /* the phone's time isn't taken */
    muse_clock_set_sync_from(MUSE_CLOCK_SYNC_PHONE);
    assert(!ntp_running);
    muse_clock_set(JULY * 1000, true, -300, false, 0, false);
    assert(now.tv_sec == JULY);
    restart(false);
    assert(!ntp_running && muse_clock_sync_from() == MUSE_CLOCK_SYNC_PHONE);
}

static void test_by_hand(void)
{
    factory();
    muse_clock_set_zone(muse_tz_find("America/New_York"));
    network_time(NOON);
    muse_clock_set_automatic(false);
    assert(!ntp_running && !muse_clock_synced_at());
    struct tm local = { .tm_year = 126, .tm_mon = 6, .tm_mday = 4, .tm_hour = 9, .tm_min = 30 }, out;
    muse_clock_set_local(&local);
    muse_clock_set(NOON * 1000, true, -240, false, 0, false);   /* a phone no longer moves it */
    assert(muse_clock_local(&out) && out.tm_mon == 6 && out.tm_mday == 4 && out.tm_hour == 9 && out.tm_min == 30);
    restart(true);
    assert(!ntp_running && hour() == 9);   /* the chip kept it */
    muse_clock_set_automatic(true);
    assert(ntp_running);
    muse_clock_set_automatic(false);
    muse_clock_forget_owner();
    assert(ntp_running && muse_clock_automatic());
    /* With no zone, shown as entered. */
    factory();
    muse_clock_set_local(&local);
    assert(hour() == 9);
}

static void test_chip(void)
{
    factory();
    muse_clock_set_zone(muse_tz_find("Asia/Tokyo"));
    network_time(NOON);
    assert(chip == NOON);
    chip += 60;
    restart(true);
    assert(now.tv_sec == NOON + 60 && hour() == 21);
    chip = 0;   /* 1970: never set */
    restart(true);
    assert(hour() < 0);
}

static void test_hour_style(void)
{
    factory();
    muse_clock_set(NOON * 1000, true, 0, true, 1, false);
    assert(muse_clock_24h());
    muse_clock_set_24h(false);
    muse_clock_set(NOON * 1000, true, 0, true, 1, false);
    assert(!muse_clock_24h());
    restart(false);
    assert(!muse_clock_24h());
}

int main(void)
{
    test_zone_is_never_guessed();
    test_chosen_zone();
    test_phone_away();
    test_sync_from();
    test_by_hand();
    test_chip();
    test_hour_style();
    return 0;
}
