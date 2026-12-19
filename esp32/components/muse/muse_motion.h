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
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "muse_motion_core.h"

#if CONFIG_MUSE_MOTION_GESTURES
/* Input-task only. Returns a lift event; caller owns screen waking. */
bool muse_motion_tick(uint32_t now_ms);
void muse_motion_calibrate(bool reset);
const char *muse_motion_calibration_status(void);
bool muse_motion_active(void);
/* A live view of the tilt (Settings' level): keep sampling for the next half second; call again to keep it. */
void muse_motion_view(void);
/* The latest sample, offsets applied, in the screen's frame (muse_orient_core.h). Any task. */
void muse_motion_tilt(muse_motion_sample_t *out);
/* Shared with the input task's sleep wait so its cadence cannot delay reads. */
uint32_t muse_motion_poll_ms(void);
/* Transient playback suppression; never writes the saved speaker setting. */
bool muse_motion_quiet(void);
void muse_motion_status(void);
#if CONFIG_MUSE_AUTO_ROTATE
/* Bench (motion.accel=X,Y,Z): this sample, in the screen's frame (muse_orient_core.h), in place of the sensor's
 * for the next 3 s. */
void muse_motion_override(int x, int y, int z);
#endif
#else
static inline bool muse_motion_quiet(void) { return false; }
#endif
