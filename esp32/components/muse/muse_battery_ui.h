/* The upper part of Settings > Battery: how full it is, its last 24 hours, the last 7 days, and what used it today
 * (docs/superpowers/specs/2026-12-26-battery-page-design.md). LVGL task. */
#pragma once

#include "lvgl.h"
#include "muse_state.h"

/* Adds it to a page's list. The page goes with its objects: build it again with the next one. */
void muse_battery_ui_build(lv_obj_t *list);
/* charging: what to say while it charges. */
void muse_battery_ui_update(const muse_power_t *power, const char *charging);
