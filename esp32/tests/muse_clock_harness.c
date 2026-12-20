/* muse_clock.c (clock.inc, cut out by test_muse_clock.py): when a face may show the time. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "muse_clock.h"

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

static bool saved;
static int16_t saved_offset;
static uint8_t saved_flags;
static esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h)
{
    (void)ns;
    *h = 1;
    return saved || mode == NVS_READWRITE ? ESP_OK : ESP_FAIL;
}
static esp_err_t nvs_get_i16(nvs_handle_t h, const char *k, int16_t *v) { (void)h; (void)k; *v = saved_offset; return ESP_OK; }
static esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; (void)k; *v = saved_flags; return ESP_OK; }
static esp_err_t nvs_set_i16(nvs_handle_t h, const char *k, int16_t v) { (void)h; (void)k; saved_offset = v; return ESP_OK; }
static esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; (void)k; saved_flags = v; return ESP_OK; }
static esp_err_t nvs_commit(nvs_handle_t h) { (void)h; saved = true; return ESP_OK; }
static void nvs_close(nvs_handle_t h) { (void)h; }

static struct timeval now;
static int fake_settimeofday(const struct timeval *tv, const void *tz) { (void)tz; now = *tv; return 0; }
static int fake_gettimeofday(struct timeval *tv, void *tz) { (void)tz; *tv = now; return 0; }
#define settimeofday fake_settimeofday
#define gettimeofday fake_gettimeofday

typedef struct { void (*sync_cb)(struct timeval *); bool wait_for_sync; const char *server; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(s) { .wait_for_sync = true, .server = (s) }
static esp_sntp_config_t sntp;
static esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c) { sntp = *c; return ESP_OK; }
static const char *esp_err_to_name(esp_err_t e) { (void)e; return "error"; }

#include "clock.inc"

#define NOON 1797854400LL   /* 2026-12-21 12:00:00 UTC */

static void network_time(int64_t t)
{
    now = (struct timeval){ .tv_sec = (time_t)t };
    sntp.sync_cb(&now);
}

static void restart(bool power_lost)
{
    s_loaded = s_zone_known = false;
    s_offset = s_saved_offset = 0;
    s_flags = s_saved_flags = 0;
    if (power_lost) {
        s_synced = 0;
        now = (struct timeval){ 0 };
    }
}

int main(void)
{
    struct tm tm;
    muse_clock_start_ntp();
    assert(!muse_clock_local(&tm));

    /* Network time without a time zone shows nothing, rather than UTC. */
    network_time(NOON);
    assert(!muse_clock_local(&tm));

    /* An unproven phone's zone applies until a restart. */
    muse_clock_set(NOON * 1000, true, -300, true, 0, false);
    assert(muse_clock_local(&tm) && tm.tm_hour == 7);
    network_time(NOON + 3600);
    assert(muse_clock_local(&tm) && tm.tm_hour == 8);
    restart(false);
    assert(!muse_clock_local(&tm));

    /* A stored zone needs only the network after the power was lost. */
    muse_clock_set(NOON * 1000, true, -300, true, 1, true);
    restart(true);
    assert(!muse_clock_local(&tm));
    network_time(NOON);
    assert(muse_clock_local(&tm) && tm.tm_hour == 7 && muse_clock_24h());

    /* The next owner doesn't get the last one's zone. */
    muse_clock_forget_owner();
    assert(!muse_clock_local(&tm));
    return 0;
}
