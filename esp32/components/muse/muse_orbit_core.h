#pragma once

/*
 * Where a dim picture sits, minute by minute, so that no pixel stays lit for long. Pure C (tests/test_orbit.py).
 * It goes back and forth in straight lines, with other periods across and down, so it comes by every place. The periods
 * are Android's (SystemUI's BurnInHelper).
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The place at a minute (0 or later), from 0 to range_x and range_y px. */
void muse_orbit_place(int64_t minute, int range_x, int range_y, int *x, int *y);

#ifdef __cplusplus
}
#endif
