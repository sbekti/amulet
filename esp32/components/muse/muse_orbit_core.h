#pragma once

/*
 * The burn-in guard's pixel orbit, pure C (tests/test_orbit.py): where the
 * face sits, step by step. The steps walk round the edge of a 5 x 5 px
 * square centered on the face's own place, one pixel a step, so the face is
 * never more than MUSE_ORBIT_RADIUS px from its place and spends as long on
 * each side of it.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_ORBIT_RADIUS 2
#define MUSE_ORBIT_STEPS (8 * MUSE_ORBIT_RADIUS)

/* The face's offset at a step, in px; the walk repeats every MUSE_ORBIT_STEPS. */
void muse_orbit_offset(uint32_t step, int *dx, int *dy);

#ifdef __cplusplus
}
#endif
