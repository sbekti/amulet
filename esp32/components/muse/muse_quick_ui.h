#pragma once

/*
 * Quick Settings (CONFIG_MUSE_WATCH_UI): Wear OS's panel a swipe down from the face. The time and the
 * battery over icon toggle buttons: Wi-Fi, the phone's link, the speaker, brightness, sleep, lock,
 * Settings and power. muse_ui.c shows and hides it (a swipe up closes it). LVGL task.
 */

#include "lvgl.h"

/* Fills panel, a full-screen object muse_ui.c shows over the face. */
void muse_quick_ui_build(lv_obj_t *panel);
/* Its buttons and battery line as things are now: when it opens, and each second while it shows. */
void muse_quick_ui_refresh(void);
