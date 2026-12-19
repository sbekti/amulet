#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "muse_orbit_core.h"

int main(void)
{
    int sum_x = 0, sum_y = 0;
    int seen[2 * MUSE_ORBIT_RADIUS + 1][2 * MUSE_ORBIT_RADIUS + 1] = { { 0 } };
    for (uint32_t s = 0; s < MUSE_ORBIT_STEPS; s++) {
        int x, y, nx, ny;
        muse_orbit_offset(s, &x, &y);
        muse_orbit_offset(s + 1, &nx, &ny);
        assert(abs(x) <= MUSE_ORBIT_RADIUS && abs(y) <= MUSE_ORBIT_RADIUS);
        assert(abs(nx - x) + abs(ny - y) == 1);
        assert(!seen[x + MUSE_ORBIT_RADIUS][y + MUSE_ORBIT_RADIUS]++);
        sum_x += x;
        sum_y += y;
    }
    printf("within the radius, one pixel a step, no place twice\n");

    assert(sum_x == 0 && sum_y == 0);
    printf("as long on each side of the face's place\n");

    int x0, y0, x1, y1;
    muse_orbit_offset(3, &x0, &y0);
    muse_orbit_offset(3 + 5 * MUSE_ORBIT_STEPS, &x1, &y1);
    assert(x0 == x1 && y0 == y1);
    muse_orbit_offset(UINT32_MAX, &x0, &y0);   /* the step count's wrap: still on the walk */
    assert(abs(x0) <= MUSE_ORBIT_RADIUS && abs(y0) <= MUSE_ORBIT_RADIUS);
    printf("the walk repeats\n");
    return 0;
}
