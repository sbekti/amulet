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

#include <stdint.h>

/* The time zones to choose from: the IANA name, and its rule as a POSIX TZ string (tzdata's own, the last line of its
 * file). Every UTC offset in use has a city here. Sorted by name, so a region's are together. */
typedef struct {
    const char *name;
    const char *rule;
} muse_tz_t;

extern const muse_tz_t MUSE_TZ[];
extern const int MUSE_TZ_COUNT;

/* The zone called name, or -1. */
int muse_tz_find(const char *name);
/* Its minutes east of UTC at utc (Unix seconds), daylight saving included. */
int muse_tz_offset(int zone, int64_t utc);
/* A local date's midnight, in seconds as if it were UTC. month and day count from 1. */
int64_t muse_tz_seconds(int year, int month, int day);
/* Its city, as people write it: the name's last part, spaces for underscores. */
void muse_tz_city(int zone, char *out, int size);
