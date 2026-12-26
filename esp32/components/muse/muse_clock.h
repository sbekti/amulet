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
#pragma once

/*
 * The gadget's wall clock, set by the phone (mgcommands.h, Clock: device
 * actions set_unix_time / get_unix_time) and, where started, network time.
 * A board's clock chip keeps it while the power is off. The time goes into the system clock
 * (it keeps counting across disconnects and software restarts); the phone's
 * UTC offset and 12/24-hour choice are kept for a clock on the face and
 * persist in NVS when the caller may store them.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Takes the clock chip's time after a power-on. Once, after the board's init. */
void muse_clock_init(void);
/* From the phone: unix_ms (UTC), and the offset / flags when it sent them.
 * store false: they apply in RAM only (an unproven central on a set-up gadget). */
void muse_clock_set(int64_t unix_ms, bool has_offset, int16_t offset_min, bool has_flags, uint8_t flags, bool store);
/* Keeps the time from the network too. It carries no time zone. Once, after esp_netif_init(),
 * in a build where nothing else runs SNTP from boot. */
void muse_clock_start_ntp(void);
/* An owner change (main/app.c forget_owner_live(); main/owner_data.c erases the records): the live offset back to
 * UTC and the flags to their defaults, before anything could store them again. */
void muse_clock_forget_owner(void);
/* The time now (INT64_MIN: never set since power-on), the offset and flags. */
void muse_clock_get(int64_t *unix_ms, int16_t *offset_min, uint8_t *flags);
/* Local time for a face: false until the time and a time zone are known. */
bool muse_clock_local(struct tm *out);
/* The same for utc (Unix seconds). */
bool muse_clock_local_at(int64_t utc, struct tm *out);
/* A 24-hour clock (mg_clock_flag_24_hour). */
bool muse_clock_24h(void);
/* A minute of the day as that clock has it: "07:00" or "7:00 AM". */
static inline void muse_clock_text(unsigned minute, char *out, size_t n)
{
    unsigned hour = minute / 60 % 24;
    if (muse_clock_24h()) snprintf(out, n, "%02u:%02u", hour, minute % 60);
    else snprintf(out, n, "%u:%02u %s", hour % 12 ? hour % 12 : 12, minute % 60, hour < 12 ? "AM" : "PM");
}

/* ---- Settings > Date & time (kept in NVS, the owner's) ---- */

/* Whether the clock keeps itself right, as at first; off, it's set by hand. */
bool muse_clock_automatic(void);
void muse_clock_set_automatic(bool on);
typedef enum { MUSE_CLOCK_SYNC_BOTH, MUSE_CLOCK_SYNC_NTP, MUSE_CLOCK_SYNC_PHONE, MUSE_CLOCK_SYNC_COUNT } muse_clock_sync_t;
/* Where from, while it does. */
muse_clock_sync_t muse_clock_sync_from(void);
void muse_clock_set_sync_from(muse_clock_sync_t from);
/* When it last did (Unix seconds); 0: not since the last start, or since it was turned on. */
int64_t muse_clock_synced_at(void);
/* By hand: the local date and time. */
void muse_clock_set_local(const struct tm *local);
/* As the phone says until it's set here. */
void muse_clock_set_24h(bool on);
/* The phone's time zone where one is known, else the one chosen. */
bool muse_clock_auto_zone(void);
void muse_clock_set_auto_zone(bool on);
/* Whether the phone's is the one in use. */
bool muse_clock_zone_from_phone(void);
/* The zone chosen (MUSE_TZ, muse_tz.h); -1: none. Choosing one with another time than the phone's turns automatic off. */
int muse_clock_zone(void);
void muse_clock_set_zone(int zone);

#ifdef __cplusplus
}
#endif
