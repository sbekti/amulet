#pragma once

/*
 * The status bar (CONFIG_MUSE_WATCH_UI), iOS's: a row at a screen's top right, always Wi-Fi (its bars), the phone's
 * Bluetooth link and the battery, and, only while they apply, the speaker muted and Muse unreachable. LVGL task.
 */

#include "lvgl.h"

/* A status bar on parent, its row's vertical middle at mid px, its right edge inset from the screen's. It keeps
 * itself up to date each second until it's deleted with its parent. */
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid);
