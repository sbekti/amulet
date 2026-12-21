#include "muse_orient_core.h"

#include <stdlib.h>

void muse_orient_reset(muse_orient_t *o, int turn)
{
    *o = (muse_orient_t){ .turn = turn & 3, .candidate = -1 };
}

/* The turn whose bottom edge is clearly lowest, or -1: flat, or on the diagonal. */
static int lowest_edge(muse_motion_sample_t a)
{
    int ax = abs(a.x), ay = abs(a.y);
    if (ax < MUSE_ORIENT_TILT_MG && ay < MUSE_ORIENT_TILT_MG) {
        return -1;
    }
    if (2 * ay >= 3 * ax) {
        return a.y > 0 ? 0 : 2;
    }
    if (2 * ax >= 3 * ay) {
        return a.x > 0 ? 3 : 1;   /* the right edge up: turned counterclockwise */
    }
    return -1;
}

int muse_orient_update(muse_orient_t *o, muse_motion_sample_t a, uint32_t now_ms)
{
    bool gap = o->have_last && now_ms - o->last_ms > MUSE_ORIENT_GAP_MS;
    o->last_ms = now_ms;
    o->have_last = true;
    int edge = lowest_edge(a);
    if (edge < 0 || edge == o->turn) {
        o->candidate = -1;
        return -1;
    }
    if (edge != o->candidate || gap) {
        o->candidate = edge;
        o->since_ms = now_ms;
        return -1;
    }
    if (now_ms - o->since_ms < MUSE_ORIENT_HOLD_MS) {
        return -1;
    }
    return muse_orient_settle(o, a);
}

int muse_orient_settle(muse_orient_t *o, muse_motion_sample_t a)
{
    int edge = lowest_edge(a);
    if (edge < 0 || edge == o->turn) {
        return -1;
    }
    o->turn = edge;
    o->candidate = -1;
    return edge;
}
