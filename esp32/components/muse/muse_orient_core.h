#pragma once

/*
 * Auto-rotate's pose rules, pure C (tests/test_orient.py): which quarter turn
 * the screen should show, from the accelerometer.
 *
 * Samples are in the screen's frame as Settings > Rotation's "held upright"
 * defines it, in milli-g: +x toward the right edge, +y toward the top edge,
 * +z out of the face (muse_motion_core.h). At rest the sensor reads the
 * reaction to gravity, so the edge pointing up reads about +1000.
 *
 * A turn needs the screen tilted at least MUSE_ORIENT_TILT_MG within its own
 * plane (about 30 degrees from flat), one edge clearly lowest (its axis at
 * least 1.5 times the other: no switching on the diagonal), held for
 * MUSE_ORIENT_HOLD_MS. Flat, face up or face down, keeps the turn it has.
 */

#include <stdbool.h>
#include <stdint.h>

#include "muse_motion_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_ORIENT_TILT_MG 500
#define MUSE_ORIENT_HOLD_MS 300
#define MUSE_ORIENT_GAP_MS 1000   /* samples further apart than this start the hold again */

typedef struct {
    int turn;        /* the quarter turn shown: 0 upright, 1 turned 90 degrees clockwise, 2 upside down, 3 turned 90 counterclockwise */
    int candidate;   /* the turn being held, or -1 */
    uint32_t since_ms, last_ms;
    bool have_last;
} muse_orient_t;

/* Starts from the turn on show. */
void muse_orient_reset(muse_orient_t *o, int turn);
/* The quarter turn to show now when it changes, else -1. */
int muse_orient_update(muse_orient_t *o, muse_motion_sample_t a, uint32_t now_ms);
/* The same, without the hold: a pickup shows the right way up as the screen wakes. */
int muse_orient_settle(muse_orient_t *o, muse_motion_sample_t a);

#ifdef __cplusplus
}
#endif
