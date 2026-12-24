#pragma once

/* The standby clock (Display > Standby Clock): the time, the date and the battery on black, for a dim screen that stays on.
 * LVGL task. */

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* Over all that parent shows. */
void muse_standby_open(lv_obj_t *parent);
/* The current minute, in its place for it (muse_orbit_core.h). Draws only what changed. */
void muse_standby_tick(void);
void muse_standby_close(void);
/* Minutes since 1970, or since the start while the time isn't known. */
int64_t muse_standby_minute(void);
