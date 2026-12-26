#pragma once

/*
 * The status bar (CONFIG_MUSE_CHARM_UI): from a screen's top right to the left, the battery, Wi-Fi (its bars) and the
 * phone's Bluetooth link, then, only while they apply, Tailscale, Muse unreachable, Guest Mode, a recording and the speaker muted.
 * What doesn't fit beside the clock goes on in a second row right under the first. LVGL task.
 */

#include "lvgl.h"

/* A status bar on parent, its row's vertical middle at mid px, its right edge inset from the screen's. clock_w
 * is the room, in px, for the time at the top left. muted: whether it shows the speaker muted. It keeps itself up to date each second
 * until it's deleted with its parent. */
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted);
/* Its sign of a recording alone, for a screen without the bar. */
lv_obj_t *muse_status_bar_microphone(lv_obj_t *parent);
