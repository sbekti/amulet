#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Draws the glow (muse_glow.h) up to 60 times a second beside LVGL, which has its own pace, on the core that the voice doesn't
 * use. All but the lock are for LVGL's task.
 */

/* Once the glow is on. Without memory for its tasks, muse_glow_task_run() never draws. */
void muse_glow_task_start(void);
void muse_glow_task_stop(void);

/* Draws from now on, `over` what is on the screen or behind it. False if it can't: muse_glow_kept(). */
bool muse_glow_task_run(bool over);
/* No more. Returns once nothing of it is on its way to the panel. */
void muse_glow_task_pause(void);

/* Around everything of muse_glow.h's from the start to the stop. */
void muse_glow_task_lock(void);
void muse_glow_task_unlock(void);

/* How many times it drew since the last call. */
uint32_t muse_glow_task_frames(void);
