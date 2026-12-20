#pragma once

/*
 * The face's status bar (CONFIG_MUSE_WATCH_UI), iOS's: a row at the top right, always Wi-Fi (its bars), the phone's
 * Bluetooth link and the battery, and, only while they apply, the speaker muted and Muse unreachable. LVGL task.
 */

#include "lvgl.h"

/* Builds it on parent, its icons' top at top px, its right edge inset from the screen's. */
void muse_status_bar_build(lv_obj_t *parent, int top);
/* Shows things as they are now: each face tick. */
void muse_status_bar_tick(void);
