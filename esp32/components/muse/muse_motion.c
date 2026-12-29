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

#include "muse_motion.h"
#include "muse_motion_core.h"
#include "muse_board.h"
#include "muse_settings.h"
#include "esp_log.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static muse_motion_core_t s_core;
static bool s_requested, s_polled, s_fast;
static atomic_bool s_active, s_quiet;
static atomic_int s_pose;
static atomic_int s_x, s_y, s_z;
#define RETRY_MS 5000   /* after a failed read or start: one lost I2C transfer must not end the gestures */
static uint32_t s_last_poll, s_last_sample;
#if CONFIG_MUSE_AUTO_ROTATE
#include "esp_timer.h"
#include "muse_orient_core.h"
#include "muse_ui.h"
static muse_orient_t s_orient;
static bool s_orienting;   /* Auto was on at the last sample: off and on again starts from the turn on show */
/* Bench (motion.accel=): a sample in place of the sensor's until override_until (ms). */
static atomic_int s_override_x, s_override_y, s_override_z;
static atomic_uint s_override_until;
#define OVERRIDE_MS 3000

void muse_motion_override(int x, int y, int z)
{
    atomic_store(&s_override_x, x);
    atomic_store(&s_override_y, y);
    atomic_store(&s_override_z, z);
    atomic_store(&s_override_until, (uint32_t)(esp_timer_get_time() / 1000) + OVERRIDE_MS);
}

static void orient(muse_motion_sample_t a, uint32_t now, bool picked_up)
{
    bool on = muse_settings_rotation_auto();
    if (on && !s_orienting) {
        muse_orient_reset(&s_orient, muse_ui_rotation());
    }
    s_orienting = on;
    int turn = !on ? -1 : picked_up ? muse_orient_settle(&s_orient, a) : muse_orient_update(&s_orient, a, now);
    if (turn >= 0) {
        muse_ui_request_turn(turn);
    }
}
#endif
static bool s_was_asleep;
static atomic_uint s_wakes;
static atomic_uint s_detection_ms;

/* Only the input task reads the sensor or changes the offsets. */
enum { LEVEL_IDLE, LEVEL_START, LEVEL_RESET, LEVEL_SAMPLING, LEVEL_SAVED, LEVEL_UNSTABLE, LEVEL_FAILED };
static atomic_int s_level;
static int16_t s_offset[2];

void muse_motion_calibrate(bool reset)
{
    int state = atomic_load(&s_level);
    if (state != LEVEL_START && state != LEVEL_RESET && state != LEVEL_SAMPLING) {
        atomic_store(&s_level, reset ? LEVEL_RESET : LEVEL_START);
    }
}

const char *muse_motion_calibration_status(void)
{
    switch (atomic_load(&s_level)) {
    case LEVEL_START:
    case LEVEL_RESET:
    case LEVEL_SAMPLING: return "Keep still...";
    case LEVEL_SAVED: return "Saved";
    case LEVEL_UNSTABLE: return "Lay flat and retry";
    case LEVEL_FAILED: return "Calibration failed";
    default: return "Lay flat, face up";
    }
}

static void save_level(int x, int y)
{
    int16_t xy[] = { x, y };
    if (!muse_settings_save_level(xy)) {
        atomic_store(&s_level, LEVEL_FAILED);
        return;
    }
    s_offset[0] = xy[0];
    s_offset[1] = xy[1];
    muse_motion_reset(&s_core);
    atomic_store(&s_level, LEVEL_SAVED);
}

static void sample_level(muse_motion_sample_t a)
{
    static int count, sum_x, sum_y;
    static muse_motion_sample_t first;
    if (atomic_load(&s_level) == LEVEL_START) {
        first = a;
        count = sum_x = sum_y = 0;
        atomic_store(&s_level, LEVEL_SAMPLING);
    }
    /* One stationary second at 20 Hz. A tilted device must not overwrite a good calibration. */
    if (a.z < 850 || a.z > 1150 || abs(a.x) > 400 || abs(a.y) > 400 ||
        abs(a.x - first.x) > 80 || abs(a.y - first.y) > 80 || abs(a.z - first.z) > 80) {
        atomic_store(&s_level, LEVEL_UNSTABLE);
        return;
    }
    sum_x += a.x;
    sum_y += a.y;
    if (++count == 20) save_level(sum_x / count, sum_y / count);
}

/* Who watches the tilt (muse_motion_tilt): the polls still owed to it, half a second's. */
#define VIEW_MS 10
#define VIEW_POLLS 50
#define GESTURE_MS 50   /* what the gestures were made for */
static atomic_int s_view_polls;

static bool viewed(void)
{
    return atomic_load(&s_view_polls) > 0;
}

bool muse_motion_tilt(int turn, muse_motion_sample_t *out)
{
    atomic_store(&s_view_polls, VIEW_POLLS);
    int16_t x = (int16_t)atomic_load(&s_x), y = (int16_t)atomic_load(&s_y), z = (int16_t)atomic_load(&s_z);
    switch (turn) {
    case 1: *out = (muse_motion_sample_t){ y, -x, z }; break;
    case 2: *out = (muse_motion_sample_t){ -x, -y, z }; break;
    case 3: *out = (muse_motion_sample_t){ -y, x, z }; break;
    default: *out = (muse_motion_sample_t){ x, y, z }; break;
    }
    return muse_motion_active() && (x || y || z);   /* gravity is never 0 */
}

bool muse_motion_active(void) { return atomic_load(&s_active); }
bool muse_motion_quiet(void) { return atomic_load(&s_quiet); }
uint32_t muse_motion_poll_ms(void)
{
    int state = atomic_load(&s_level);
    bool lifting = muse_settings_lift_wake() && !s_core.still;   /* still, a slow sample is enough to see it move */
    bool measuring = state == LEVEL_START || state == LEVEL_SAMPLING;
    if (measuring || (lifting && !viewed())) return GESTURE_MS;
    return viewed() ? VIEW_MS : muse_state_asleep() ? 250 : 100;
}

static void clear_state(void)
{
    muse_motion_reset(&s_core);
    atomic_store(&s_quiet, false);
    atomic_store(&s_pose, MUSE_POSE_UNKNOWN);
    atomic_store(&s_x, 0);
    atomic_store(&s_y, 0);
    atomic_store(&s_z, 0);
}

static void failed(esp_err_t err)
{
    int level = atomic_load(&s_level);
    if (level == LEVEL_START || level == LEVEL_SAMPLING) atomic_store(&s_level, LEVEL_FAILED);
    atomic_store(&s_active, false);
    clear_state();
    (void)muse_board->motion_enable(false);
    ESP_LOGW("muse_motion", "motion off (%s); again in %d s", esp_err_to_name(err), RETRY_MS / 1000);
}

bool muse_motion_tick(uint32_t now)
{
    bool asleep = muse_state_asleep();
    if (asleep && !s_was_asleep) {
        /* A movement made before pressing Sleep must not immediately undo
         * that explicit action. Start the next pickup from the current pose. */
        s_core.woke = false;
        if (s_core.have_reference) s_core.reference = s_core.filtered;
    }
    s_was_asleep = asleep;
    static bool loaded;
    if (!loaded) {
        muse_settings_read_level(s_offset);
        loaded = true;
    }
    int level = atomic_load(&s_level);
    if (level == LEVEL_RESET) save_level(0, 0);
    bool measuring = level == LEVEL_START || level == LEVEL_SAMPLING;
    bool wanted = measuring || viewed() || muse_settings_lift_wake() || muse_settings_face_down_quiet();
#if CONFIG_MUSE_AUTO_ROTATE
    wanted = wanted || muse_settings_rotation_auto();
#endif
    bool retry = wanted && !muse_motion_active() && (uint32_t)(now - s_last_sample) >= RETRY_MS;
    if (wanted != s_requested || retry) {
        s_requested = wanted;
        clear_state();
        s_polled = false;
        if (!muse_board->motion_enable || !muse_board->motion_read) return false;
        esp_err_t err = muse_board->motion_enable(wanted);   /* it starts slow */
        s_fast = false;
        atomic_store(&s_active, wanted && err == ESP_OK);
        s_last_sample = now;
        if (err != ESP_OK) failed(err);
    }
    if (!muse_motion_active()) {
        if (measuring) atomic_store(&s_level, LEVEL_FAILED);
        return false;
    }
    /* Lift wake follows the 21 Hz sensor at 20 Hz while it moves; still, and quiet-only, keep the
     * slower cadence. The input wait uses this same interval. */
    uint32_t interval = muse_motion_poll_ms();
    if (s_polled && (uint32_t)(now - s_last_poll) < interval) return false;
    s_polled = true;
    s_last_poll = now;
    if (viewed()) {
        atomic_fetch_sub(&s_view_polls, 1);
    }
    if (muse_board->motion_fast && s_fast != viewed() && muse_board->motion_fast(!s_fast) == ESP_OK) s_fast = !s_fast;
    muse_motion_sample_t a;
    esp_err_t err = muse_board->motion_read(&a);
#if CONFIG_MUSE_AUTO_ROTATE
    if (!measuring && (int32_t)(atomic_load(&s_override_until) - now) > 0) {
        a = (muse_motion_sample_t){ (int16_t)atomic_load(&s_override_x), (int16_t)atomic_load(&s_override_y),
                                    (int16_t)atomic_load(&s_override_z) };
        err = ESP_OK;
    }
#endif
    if (err == ESP_ERR_NOT_FINISHED && (uint32_t)(now - s_last_sample) < 1000) return false;
    s_last_sample = now;
    if (err != ESP_OK) {
        failed(err);
        return false;
    }
    if (measuring) {
        sample_level(a);
        return false;
    }
    a.x -= s_offset[0];
    a.y -= s_offset[1];
    atomic_store(&s_x, a.x);
    atomic_store(&s_y, a.y);
    atomic_store(&s_z, a.z);
    static uint32_t moved;
    if (viewed() && now - moved < GESTURE_MS) return false;
    moved = now;
    bool wake = muse_motion_update(&s_core, a, now);
#if CONFIG_MUSE_AUTO_ROTATE
    orient(a, now, wake);
#endif
    atomic_store(&s_pose, s_core.pose);
    atomic_store(&s_quiet, muse_settings_face_down_quiet() && s_core.pose == MUSE_POSE_DOWN);
    wake = wake && muse_settings_lift_wake();
    if (wake && asleep) {
        atomic_fetch_add(&s_wakes, 1);
        atomic_store(&s_detection_ms, (uint32_t)(now - s_core.moved_ms));
    }
    return wake;
}

void muse_motion_status(void)
{
    static const char *const poses[] = { "unknown", "face_up", "face_down", "upright" };
    /* Diagnostic fields are individual snapshots, not a synchronized frame. */
    printf("@motion {\"active\":%s,\"lift_wake\":%s,\"face_down_quiet\":%s,\"quiet\":%s,"
           "\"pose\":\"%s\",\"accel_mg\":[%d,%d,%d],\"asleep\":%s,\"wakes\":%u,\"detect_ms\":%u}\n",
           muse_motion_active() ? "true" : "false", muse_settings_lift_wake() ? "true" : "false",
           muse_settings_face_down_quiet() ? "true" : "false", muse_motion_quiet() ? "true" : "false",
           poses[atomic_load(&s_pose)], atomic_load(&s_x), atomic_load(&s_y), atomic_load(&s_z),
           muse_state_asleep() ? "true" : "false", atomic_load(&s_wakes), atomic_load(&s_detection_ms));
#if CONFIG_MUSE_AUTO_ROTATE
    printf("@motion.rotate {\"auto\":%s,\"turn\":%d}\n", muse_settings_rotation_auto() ? "true" : "false",
           muse_ui_rotation());
#endif
    fflush(stdout);
}
