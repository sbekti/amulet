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

/* The apps API's sound_*: short .opus files from the app's memory (components/muse/muse_clip.h). */

#include "muse_apps_priv.h"
#include "muse_clip.h"

#if CONFIG_MUSE_CLIP
#include "muse_motion.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_voice.h"

static void done(int32_t op, muse_clip_result_t result)
{
    muse_apps_op_finish(op, result == MUSE_CLIP_BAD ? GADGET_ERR_FAILED : result == MUSE_CLIP_CUT, NULL, 0);
}

int32_t gadget_sound_play(wasm_exec_env_t env, const void *data, uint32_t len)
{
    if (!data || !len) return GADGET_ERR_ARG;
    if (len > MUSE_CLIP_BYTES_MAX) return GADGET_ERR_TOO_LARGE;
    if (muse_state_mode(NULL) != MUSE_MODE_IDLE || muse_voice_in_call()) return GADGET_ERR_BUSY;
    if (!muse_settings_speaker_on() || !muse_settings_volume() || muse_motion_quiet()) return GADGET_ERR_DENIED;
    int32_t op = muse_apps_op_begin(env, NULL, 0);
    if (op < 0) return op;
    if (!muse_clip_play(data, len, op, done)) muse_apps_op_finish(op, GADGET_ERR_NO_MEMORY, NULL, 0);
    muse_state_nudge();   /* the voice task may rest */
    return op;
}

void gadget_sound_stop(wasm_exec_env_t env)
{
    (void)env;
    muse_clip_stop();
}
#endif
