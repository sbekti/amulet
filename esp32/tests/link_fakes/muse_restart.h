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

/* muse_restart.h for the host harnesses: a marked restart is esp_restart() here. */
#include <stdbool.h>
#include "esp_system.h"

/* The reasons, in the real header's order, so host code can name them. */
typedef enum { MUSE_RESTART_OTHER = 1, MUSE_RESTART_CONSOLE, MUSE_RESTART_OTA, MUSE_RESTART_SETUP,
               MUSE_RESTART_SAFE_OFF, MUSE_RESTART_SAFE_ON, MUSE_RESTART_LINK_STALL, MUSE_RESTART_SPECTRUM,
               MUSE_RESTART_SPECTRUM_EXIT, MUSE_RESTART_RADIO, MUSE_RESTART_WHY_COUNT } muse_restart_why_t;

/* The host never boots into a radio mode (muse_restart.h). */
static inline bool muse_restart_radio_mode(void) { return false; }
#define muse_restart(why) ((void)(why), esp_restart())
#define muse_restart_soon(why) muse_restart(why)
#define muse_restart_soon_after(why, delay_ms) ((void)(delay_ms), muse_restart(why))
#define MUSE_RESTART_TASK_STACK 4096
#define muse_restart_set_drain(fn) ((void)(fn))
