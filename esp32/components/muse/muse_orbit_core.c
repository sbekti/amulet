#include "muse_orbit_core.h"

void muse_orbit_offset(uint32_t step, int *dx, int *dy)
{
    const int r = MUSE_ORBIT_RADIUS, side = 2 * r;
    int s = (int)(step % MUSE_ORBIT_STEPS), k = s % side;
    switch (s / side) {
    case 0: *dx = -r + k; *dy = -r;     break;   /* along the top, rightward */
    case 1: *dx = r;      *dy = -r + k; break;   /* down the right */
    case 2: *dx = r - k;  *dy = r;      break;   /* along the bottom, leftward */
    default: *dx = -r;    *dy = r - k;  break;   /* up the left */
    }
}
