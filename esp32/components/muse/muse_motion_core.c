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

#include "muse_motion_core.h"
#include <math.h>
#include <string.h>

void muse_motion_reset(muse_motion_core_t *s)
{
    memset(s, 0, sizeof(*s));
}

static int64_t distance_sq(muse_motion_sample_t a, muse_motion_sample_t b)
{
    int32_t x = (int32_t)a.x - b.x, y = (int32_t)a.y - b.y, z = (int32_t)a.z - b.z;
    return (int64_t)x*x + (int64_t)y*y + (int64_t)z*z;
}

/* Raised to view: gravity has turned at least 35 degrees from where the charm last rested (Android's tilt detector;
 * a 600 mg chord), and holds steady at a readable angle: neither facing down nor within 30 degrees of lying flat,
 * where it rests on a table. A hand's tremor moves it up to about 160 mg between samples; a flip or a landing's
 * wobble does not hold that steady for 150 ms. */
#define TURN_MG 600
#define STEADY_MG 160
#define HOLD_MS 150
#define READABLE_MIN_Z -250
#define FLAT_Z 866

bool muse_motion_update(muse_motion_core_t *s, muse_motion_sample_t raw, uint32_t now)
{
    if (s->have_sample && (uint32_t)(now - s->last_ms) > 500) muse_motion_reset(s);
    s->have_sample = true;
    s->last_ms = now;
    if (s->woke && (uint32_t)(now - s->wake_ms) > 1500) s->woke = false;
    bool still = (uint32_t)(now - s->still_ms) >= 600;
    if (distance_sq(raw, s->still_reference) > 60LL*60) {
        if (still) s->moved_ms = now;
        s->still_reference = raw;
        s->still_ms = now;
        still = false;
    }
    s->still = still;
    int64_t mag = (int64_t)raw.x*raw.x + (int64_t)raw.y*raw.y + (int64_t)raw.z*raw.z;
    if (mag < 750LL*750 || mag > 1250LL*1250) {
        /* Brief acceleration bursts are normal during a pickup. Do not
         * discard its resting reference; require fresh gravity samples before waking. */
        if (!s->bad) s->bad_ms = now;
        s->bad = true;
        s->view_since_ms = now;
        s->candidate = MUSE_POSE_UNKNOWN;
        s->since_ms = now;
        if ((uint32_t)(now - s->bad_ms) > 500) {
            s->have_reference = s->filter_valid = false;
            s->pose = MUSE_POSE_UNKNOWN;
        }
        return false;
    }
    s->bad = false;
    /* Direction comes from normalized, low-pass-filtered gravity rather
     * than acceleration magnitude. */
    float scale = 1000.0f / sqrtf((float)mag);
    muse_motion_sample_t a = { (int16_t)(raw.x*scale), (int16_t)(raw.y*scale), (int16_t)(raw.z*scale) };
    if (s->filter_valid) {
        a.x = (s->filtered.x + 2*a.x) / 3;
        a.y = (s->filtered.y + 2*a.y) / 3;
        a.z = (s->filtered.z + 2*a.z) / 3;
        float norm = 1000.0f / sqrtf((float)((int32_t)a.x*a.x + (int32_t)a.y*a.y + (int32_t)a.z*a.z));
        a.x = (int16_t)(a.x*norm);
        a.y = (int16_t)(a.y*norm);
        a.z = (int16_t)(a.z*norm);
    }
    bool stable = s->filter_valid && distance_sq(a, s->filtered) <= (int64_t)STEADY_MG*STEADY_MG;
    s->filter_valid = true;
    s->filtered = a;
    if (still) {
        s->reference = a;
        s->have_reference = true;
    }
    bool viewing = s->have_reference && stable && a.z >= READABLE_MIN_Z && a.z <= FLAT_Z &&
                   distance_sq(a, s->reference) >= (int64_t)TURN_MG*TURN_MG;
    bool wake = false;
    if (!viewing) {
        s->view_since_ms = now;
    } else if ((uint32_t)(now - s->view_since_ms) >= HOLD_MS) {
        wake = !s->woke;
        if (wake) {
            s->woke = true;
            s->wake_ms = now;
        }
        s->reference = a;
    }
    muse_motion_pose_t p = MUSE_POSE_UNKNOWN;
    if (a.z >= (s->pose == MUSE_POSE_UP ? 650 : 800)) p = MUSE_POSE_UP;
    else if (a.z <= (s->pose == MUSE_POSE_DOWN ? -650 : -800)) p = MUSE_POSE_DOWN;
    else if (a.z > -550 && a.z < 550) p = MUSE_POSE_UPRIGHT;
    /* Turning away from face-down ends quiet at once, even at a viewing
     * angle between the poses; settling into a new pose still dwells. */
    if (s->pose == MUSE_POSE_DOWN && p != MUSE_POSE_DOWN) s->pose = MUSE_POSE_UNKNOWN;
    if (p == MUSE_POSE_UNKNOWN || p != s->candidate) {
        s->candidate = p;
        s->since_ms = now;
        return wake;
    }
    uint32_t dwell = p == MUSE_POSE_UP ? 300 : 600;
    if ((uint32_t)(now - s->since_ms) >= dwell) s->pose = p;
    return wake;
}
