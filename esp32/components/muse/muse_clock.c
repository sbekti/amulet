/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "muse_clock.h"
#include "muse_board.h"
#include "muse_keep.h"
#include "muse_owner_keys.h"
#include "muse_tz.h"

#include <string.h>
#include <sys/time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"

static const char *TAG = "muse_clock";

#define NVS_NS MUSE_CLOCK_NS   /* muse_owner_keys.h */
#define SYNCED_MAGIC 0x434C4B53u   /* "CLKS" */
#define CLOCK_FLOOR 1704067200LL   /* 2024-01-01: a chip's time before it was never set */
#define HOUR_STYLE_PHONE 2         /* s_hour_style: as the phone says, until one is chosen here */

/* Survives a software restart, as the system time does. */
static RTC_NOINIT_ATTR uint32_t s_synced;
static RTC_NOINIT_ATTR int64_t s_offset_utc;   /* when the phone said s_offset; 0: not since the power came */
static int16_t s_offset;         /* the phone's UTC offset and clock style */
static uint8_t s_flags;
static bool s_zone_known;        /* s_offset is a phone's, not the default */
static int16_t s_saved_offset;   /* what NVS holds */
static uint8_t s_saved_flags;
/* Settings > Date & time */
static bool s_automatic = true;
static uint8_t s_sync_from = MUSE_CLOCK_SYNC_BOTH;
static bool s_auto_zone = true;
static uint8_t s_hour_style = HOUR_STYLE_PHONE;
static int s_zone = -1;          /* the one chosen (MUSE_TZ), -1: none */
static int64_t s_synced_at;
static bool s_network_ready;     /* muse_clock_start_ntp() */
static bool s_ntp_running;
static bool s_loaded;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void load(void)
{
    if (s_loaded) {
        return;
    }
    s_loaded = true;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        int16_t off;
        uint8_t v;
        char zone[40];
        size_t n = sizeof(zone);
        if (nvs_get_i16(h, MUSE_CLOCK_KEY_OFFSET, &off) == ESP_OK) {
            s_offset = s_saved_offset = off;
            s_zone_known = true;
        }
        if (nvs_get_u8(h, "flags", &v) == ESP_OK) {
            s_flags = s_saved_flags = v;
        }
        if (nvs_get_u8(h, "automatic", &v) == ESP_OK) {
            s_automatic = v;
        }
        if (nvs_get_u8(h, "sync_from", &v) == ESP_OK && v < MUSE_CLOCK_SYNC_COUNT) {
            s_sync_from = v;
        }
        if (nvs_get_u8(h, "auto_zone", &v) == ESP_OK) {
            s_auto_zone = v;
        }
        if (nvs_get_u8(h, "hours", &v) == ESP_OK) {
            s_hour_style = v;
        }
        if (nvs_get_str(h, "zone", zone, &n) == ESP_OK) {
            s_zone = muse_tz_find(zone);
        }
        nvs_close(h);
    }
}

static void save_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static bool syncs_from(muse_clock_sync_t source)
{
    return s_automatic && (s_sync_from == MUSE_CLOCK_SYNC_BOTH || s_sync_from == source);
}

static void mark_synced(int64_t utc)
{
    portENTER_CRITICAL(&s_mux);
    s_synced_at = utc;
    portEXIT_CRITICAL(&s_mux);
}

/* Alarms ring at times of day. */
static void tell_alarms(void)
{
#if CONFIG_MUSE_CHARM_UI
    muse_keep_clock_changed();
#endif
}

/* The chosen zone had the phone's time when it last said its own: its rule then also knows it after daylight saving changes. */
static bool zone_agrees(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return muse_tz_offset(s_zone, s_offset_utc ? s_offset_utc : tv.tv_sec) == s_offset;
}

/* Minutes east of UTC at utc; false while no zone is known. */
static bool offset_at(int64_t utc, int *min)
{
    load();
    if (s_zone >= 0 && (!(s_auto_zone && s_zone_known) || zone_agrees())) {
        *min = muse_tz_offset(s_zone, utc);
        return true;
    }
    *min = s_offset;
    return s_zone_known;
}

static void mark_set(void)
{
    portENTER_CRITICAL(&s_mux);
    s_synced = SYNCED_MAGIC;
    portEXIT_CRITICAL(&s_mux);
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (muse_board && muse_board->clock_write) {
        esp_err_t err = muse_board->clock_write((int64_t)tv.tv_sec + (tv.tv_usec >= 500000));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "clock chip not set: %s", esp_err_to_name(err));
        }
    }
    tell_alarms();
}

static void set_time(int64_t unix_ms)
{
    struct timeval tv = { .tv_sec = (time_t)(unix_ms / 1000), .tv_usec = (suseconds_t)((unix_ms % 1000) * 1000) };
    if (tv.tv_usec < 0) {
        tv.tv_sec -= 1;
        tv.tv_usec += 1000000;
    }
    settimeofday(&tv, NULL);
    mark_set();
}

void muse_clock_init(void)
{
    load();
    int64_t utc;
    if (s_synced != SYNCED_MAGIC) {
        s_offset_utc = 0;
    }
    if (s_synced == SYNCED_MAGIC || !muse_board->clock_read) {
        return;
    }
    esp_err_t err = muse_board->clock_read(&utc);
    if (err != ESP_OK || utc < CLOCK_FLOOR) {
        ESP_LOGI(TAG, "no time in the clock chip: %s", err != ESP_OK ? esp_err_to_name(err) : "never set");
        return;
    }
    struct timeval tv = { .tv_sec = (time_t)utc };
    settimeofday(&tv, NULL);
    s_synced = SYNCED_MAGIC;
    ESP_LOGI(TAG, "set from the clock chip: %lld", (long long)utc);
}

void muse_clock_set(int64_t unix_ms, bool has_offset, int16_t offset_min, bool has_flags, uint8_t flags, bool store)
{
    load();
    bool take_time = syncs_from(MUSE_CLOCK_SYNC_PHONE);
    if (take_time) {
        set_time(unix_ms);
        mark_synced(unix_ms / 1000);
    }
    portENTER_CRITICAL(&s_mux);
    s_zone_known = true;
    if (has_offset) {
        s_offset = offset_min;
        s_offset_utc = unix_ms / 1000;
    }
    if (has_flags) {
        s_flags = flags;
    }
    int16_t off = s_offset;
    uint8_t fl = s_flags;
    portEXIT_CRITICAL(&s_mux);
    tell_alarms();
    if (store && (off != s_saved_offset || fl != s_saved_flags)) {
        /* Only when they change: no flash write on every connection. */
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_i16(h, MUSE_CLOCK_KEY_OFFSET, off);
            nvs_set_u8(h, "flags", fl);
            if (nvs_commit(h) == ESP_OK) {
                s_saved_offset = off;
                s_saved_flags = fl;
            }
            nvs_close(h);
        }
    }
    ESP_LOGI(TAG, "%s from the phone: UTC offset %+d min, %s clock%s", take_time ? "set" : "time not taken", off,
             fl & 1 ? "24-hour" : "12-hour", store ? "" : " (not stored: no token proof)");
}

static void on_ntp_sync(struct timeval *tv)
{
    mark_synced(tv->tv_sec);
    mark_set();
    ESP_LOGI(TAG, "set from the network: %lld", (long long)tv->tv_sec);
}

/* NTP on or off, as the settings say. */
static void update_ntp(void)
{
    bool run = s_network_ready && syncs_from(MUSE_CLOCK_SYNC_NTP);
    if (run == s_ntp_running) {
        return;
    }
    if (!run) {
        esp_netif_sntp_deinit();
        s_ntp_running = false;
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = on_ntp_sync;
    cfg.wait_for_sync = false;
    esp_err_t err = esp_netif_sntp_init(&cfg);
    s_ntp_running = err == ESP_OK;
    if (!s_ntp_running) {
        ESP_LOGW(TAG, "network time didn't start: %s", esp_err_to_name(err));
    }
}

void muse_clock_start_ntp(void)
{
    load();
    s_network_ready = true;
    update_ntp();
}

void muse_clock_forget_owner(void)
{
    load();
    portENTER_CRITICAL(&s_mux);
    s_offset = 0;
    s_offset_utc = 0;
    s_flags = 0;
    s_zone_known = false;
    s_automatic = true;
    s_sync_from = MUSE_CLOCK_SYNC_BOTH;
    s_auto_zone = true;
    s_hour_style = HOUR_STYLE_PHONE;
    s_zone = -1;
    s_saved_offset = 0;   /* what NVS holds once its records are erased: the next owner's are stored, any value */
    s_saved_flags = 0;
    portEXIT_CRITICAL(&s_mux);
    update_ntp();
}

void muse_clock_get(int64_t *unix_ms, int16_t *offset_min, uint8_t *flags)
{
    load();
    struct timeval tv;
    gettimeofday(&tv, NULL);
    *unix_ms = s_synced == SYNCED_MAGIC ? (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000 : INT64_MIN;
    int off;
    offset_at(tv.tv_sec, &off);
    *offset_min = (int16_t)off;
    *flags = muse_clock_24h();
}

bool muse_clock_local_at(int64_t utc, struct tm *out)
{
    int off;
    if (!offset_at(utc, &off)) {
        return false;
    }
    time_t t = (time_t)(utc + off * 60);
    gmtime_r(&t, out);
    return true;
}

bool muse_clock_local(struct tm *out)
{
    int64_t ms;
    int16_t off;
    uint8_t fl;
    muse_clock_get(&ms, &off, &fl);
    return ms != INT64_MIN && muse_clock_local_at(ms / 1000, out);
}

bool muse_clock_24h(void)
{
    load();
    return (s_hour_style == HOUR_STYLE_PHONE ? s_flags : s_hour_style) & 1;
}

/* ---- Settings > Date & time ---- */

bool muse_clock_automatic(void)
{
    load();
    return s_automatic;
}

void muse_clock_set_automatic(bool on)
{
    load();
    s_automatic = on;
    mark_synced(0);
    update_ntp();
    save_u8("automatic", on);
}

muse_clock_sync_t muse_clock_sync_from(void)
{
    load();
    return s_sync_from;
}

void muse_clock_set_sync_from(muse_clock_sync_t from)
{
    load();
    s_sync_from = from;
    update_ntp();
    save_u8("sync_from", from);
}

int64_t muse_clock_synced_at(void)
{
    portENTER_CRITICAL(&s_mux);
    int64_t at = s_synced_at;
    portEXIT_CRITICAL(&s_mux);
    return at;
}

void muse_clock_set_24h(bool on)
{
    load();
    s_hour_style = on;
    save_u8("hours", on);
}

bool muse_clock_auto_zone(void)
{
    load();
    return s_auto_zone;
}

void muse_clock_set_auto_zone(bool on)
{
    load();
    s_auto_zone = on;
    save_u8("auto_zone", on);
    tell_alarms();
}

int muse_clock_zone(void)
{
    load();
    return s_zone;
}

bool muse_clock_zone_from_phone(void)
{
    load();
    return s_zone_known && (s_auto_zone || s_zone < 0);
}

void muse_clock_set_zone(int zone)
{
    load();
    s_zone = zone;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "zone", MUSE_TZ[zone].name);
        nvs_commit(h);
        nvs_close(h);
    }
    /* Somewhere the phone isn't: the choice counts, not the phone. */
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (s_auto_zone && s_zone_known && muse_tz_offset(zone, tv.tv_sec) != s_offset) {
        muse_clock_set_auto_zone(false);
    }
    tell_alarms();
}

void muse_clock_set_local(const struct tm *local)
{
    int off;
    int64_t as_utc = muse_tz_seconds(local->tm_year + 1900, local->tm_mon + 1, local->tm_mday) +
                     local->tm_hour * 3600 + local->tm_min * 60 + local->tm_sec;
    if (!offset_at(as_utc, &off)) {
        muse_clock_set_zone(muse_tz_find("Etc/UTC"));   /* no zone yet: the time shows as it was entered */
    }
    offset_at(as_utc - off * 60, &off);   /* the offset at that moment, not at the same hour in UTC */
    set_time((as_utc - off * 60) * 1000);
}
