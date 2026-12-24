#include "muse_orbit_core.h"

#define PERIOD_X 83   /* minutes */
#define PERIOD_Y 521

static int zigzag(int64_t minute, int period, int range)
{
    int at = (int)(minute % period) * 2;
    return range * (at < period ? at : 2 * period - at) / period;
}

void muse_orbit_place(int64_t minute, int range_x, int range_y, int *x, int *y)
{
    *x = zigzag(minute, PERIOD_X, range_x);
    *y = zigzag(minute, PERIOD_Y, range_y);
}
