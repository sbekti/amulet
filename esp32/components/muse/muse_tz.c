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
#include "muse_tz.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HOUR 3600
#define DAY (24 * HOUR)

/* tzdata 2026c. test_muse_tz.py compares them with the host's. */
const muse_tz_t MUSE_TZ[] = {
    { "Africa/Cairo", "EET-2EEST,M4.5.5/0,M10.5.4/24" },
    { "Africa/Johannesburg", "SAST-2" },
    { "Africa/Lagos", "WAT-1" },
    { "Africa/Nairobi", "EAT-3" },
    { "America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0" },
    { "America/Argentina/Buenos_Aires", "<-03>3" },
    { "America/Bogota", "<-05>5" },
    { "America/Caracas", "<-04>4" },
    { "America/Chicago", "CST6CDT,M3.2.0,M11.1.0" },
    { "America/Denver", "MST7MDT,M3.2.0,M11.1.0" },
    { "America/Halifax", "AST4ADT,M3.2.0,M11.1.0" },
    { "America/Havana", "CST5CDT,M3.2.0/0,M11.1.0/1" },
    { "America/Lima", "<-05>5" },
    { "America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0" },
    { "America/Mexico_City", "CST6" },
    { "America/New_York", "EST5EDT,M3.2.0,M11.1.0" },
    { "America/Noronha", "<-02>2" },
    { "America/Nuuk", "<-02>2<-01>,M3.5.0/-1,M10.5.0/0" },
    { "America/Phoenix", "MST7" },
    { "America/Puerto_Rico", "AST4" },
    { "America/Santiago", "<-04>4<-03>,M9.1.6/24,M4.1.6/24" },
    { "America/Sao_Paulo", "<-03>3" },
    { "America/St_Johns", "NST3:30NDT,M3.2.0,M11.1.0" },
    { "America/Toronto", "EST5EDT,M3.2.0,M11.1.0" },
    { "America/Vancouver", "MST7" },
    { "Asia/Almaty", "<+05>-5" },
    { "Asia/Baghdad", "<+03>-3" },
    { "Asia/Bangkok", "<+07>-7" },
    { "Asia/Dhaka", "<+06>-6" },
    { "Asia/Dubai", "<+04>-4" },
    { "Asia/Ho_Chi_Minh", "<+07>-7" },
    { "Asia/Hong_Kong", "HKT-8" },
    { "Asia/Jakarta", "WIB-7" },
    { "Asia/Jerusalem", "IST-2IDT,M3.4.4/26,M10.5.0" },
    { "Asia/Kabul", "<+0430>-4:30" },
    { "Asia/Karachi", "PKT-5" },
    { "Asia/Kathmandu", "<+0545>-5:45" },
    { "Asia/Kolkata", "IST-5:30" },
    { "Asia/Manila", "PST-8" },
    { "Asia/Riyadh", "<+03>-3" },
    { "Asia/Seoul", "KST-9" },
    { "Asia/Shanghai", "CST-8" },
    { "Asia/Singapore", "<+08>-8" },
    { "Asia/Taipei", "CST-8" },
    { "Asia/Tehran", "<+0330>-3:30" },
    { "Asia/Tokyo", "JST-9" },
    { "Asia/Vladivostok", "<+10>-10" },
    { "Asia/Yangon", "<+0630>-6:30" },
    { "Atlantic/Azores", "<-01>1<+00>,M3.5.0/0,M10.5.0/1" },
    { "Atlantic/Cape_Verde", "<-01>1" },
    { "Atlantic/Reykjavik", "GMT0" },
    { "Australia/Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3" },
    { "Australia/Brisbane", "AEST-10" },
    { "Australia/Darwin", "ACST-9:30" },
    { "Australia/Eucla", "<+0845>-8:45" },
    { "Australia/Lord_Howe", "<+1030>-10:30<+11>-11,M10.1.0,M4.1.0" },
    { "Australia/Perth", "AWST-8" },
    { "Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3" },
    { "Etc/UTC", "UTC0" },
    { "Europe/Amsterdam", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Europe/Istanbul", "<+03>-3" },
    { "Europe/Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0" },
    { "Europe/London", "GMT0BST,M3.5.0/1,M10.5.0" },
    { "Europe/Madrid", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Moscow", "MSK-3" },
    { "Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Rome", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Samara", "<+04>-4" },
    { "Europe/Stockholm", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Europe/Zurich", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Pacific/Apia", "<+13>-13" },
    { "Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3" },
    { "Pacific/Chatham", "<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45" },
    { "Pacific/Fiji", "<+12>-12" },
    { "Pacific/Guam", "ChST-10" },
    { "Pacific/Honolulu", "HST10" },
    { "Pacific/Kiritimati", "<+14>-14" },
    { "Pacific/Marquesas", "<-0930>9:30" },
    { "Pacific/Noumea", "<+11>-11" },
    { "Pacific/Pago_Pago", "SST11" },
};
const int MUSE_TZ_COUNT = sizeof(MUSE_TZ) / sizeof(MUSE_TZ[0]);

int muse_tz_find(const char *name)
{
    for (int i = 0; i < MUSE_TZ_COUNT; i++) {
        if (!strcmp(MUSE_TZ[i].name, name)) {
            return i;
        }
    }
    return -1;
}

void muse_tz_city(int zone, char *out, int size)
{
    const char *city = strrchr(MUSE_TZ[zone].name, '/') + 1;
    int i = 0;
    for (; city[i] && i < size - 1; i++) {
        out[i] = city[i] == '_' ? ' ' : city[i];
    }
    out[i] = '\0';
}

/* "EST" or "<-03>" */
static const char *skip_name(const char *p)
{
    if (*p == '<') {
        return strchr(p, '>') + 1;
    }
    return p + strcspn(p, "+-0123456789,");
}

/* [+-]h[:mm] in seconds */
static int read_time(const char **p)
{
    int sign = **p == '-' ? -1 : 1;
    if (**p == '-' || **p == '+') {
        (*p)++;
    }
    char *end;
    int seconds = (int)strtol(*p, &end, 10) * HOUR;
    if (*end == ':') {
        seconds += (int)strtol(end + 1, &end, 10) * 60;
    }
    *p = end;
    return sign * seconds;
}

static int64_t days_from_civil(int year, int month, int day)
{
    static const int BEFORE[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int y = year - 1;
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return 365LL * y + y / 4 - y / 100 + y / 400 + BEFORE[month - 1] + (leap && month > 2) + day - 719163;
}

int64_t muse_tz_seconds(int year, int month, int day)
{
    return days_from_civil(year, month, day) * DAY;
}

/* ",Mmonth.week.weekday[/time]": that moment in year, in Unix seconds of the local time it's written in. */
static int64_t read_change(const char **p, int year)
{
    char *end;
    int month = (int)strtol(*p + 2, &end, 10);
    int week = (int)strtol(end + 1, &end, 10);
    int weekday = (int)strtol(end + 1, &end, 10);
    int64_t first = days_from_civil(year, month, 1);
    int64_t next_month = month == 12 ? days_from_civil(year + 1, 1, 1) : days_from_civil(year, month + 1, 1);
    int first_weekday = (int)((first + 4) % 7);   /* 1970-01-01 was a Thursday */
    int64_t day = first + (weekday - first_weekday + 7) % 7 + (week - 1) * 7;
    if (day >= next_month) {
        day -= 7;   /* week 5: the last one */
    }
    *p = end;
    int at = 2 * HOUR;
    if (**p == '/') {
        (*p)++;
        at = read_time(p);
    }
    return day * DAY + at;
}

int muse_tz_offset(int zone, int64_t utc)
{
    const char *p = skip_name(MUSE_TZ[zone].rule);
    int standard = -read_time(&p);
    if (!*p) {
        return standard / 60;
    }
    p = skip_name(p);
    int summer = standard + HOUR;
    if (*p != ',') {
        summer = -read_time(&p);
    }
    time_t local = (time_t)(utc + standard);
    struct tm tm;
    gmtime_r(&local, &tm);
    int year = tm.tm_year + 1900;
    int64_t start = read_change(&p, year) - standard;
    int64_t end = read_change(&p, year) - summer;
    bool in_summer = start < end ? utc >= start && utc < end : utc >= start || utc < end;
    return (in_summer ? summer : standard) / 60;
}
