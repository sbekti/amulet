#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "muse_orbit_core.h"

#define RANGE_X 51   /* the standby clock's room at 10:00 to 23:59 */
#define RANGE_Y 280
#define DAY (24 * 60)

int main(void)
{
    bool seen_x[RANGE_X + 1] = {0}, seen_y[RANGE_Y + 1] = {0};
    int64_t start = 29700000;   /* a day in 2026 */
    int x, y, last_x, last_y;
    muse_orbit_place(start, RANGE_X, RANGE_Y, &last_x, &last_y);
    for (int64_t minute = start; minute < start + DAY; minute++) {
        muse_orbit_place(minute, RANGE_X, RANGE_Y, &x, &y);
        assert(x >= 0 && x <= RANGE_X && y >= 0 && y <= RANGE_Y);
        assert(abs(x - last_x) <= 2 && abs(y - last_y) <= 2);
        seen_x[x] = seen_y[y] = true;
        last_x = x;
        last_y = y;
    }
    for (int i = 0; i < RANGE_X; i++) assert(seen_x[i] || seen_x[i + 1]);
    for (int i = 0; i < RANGE_Y; i++) assert(seen_y[i] || seen_y[i + 1]);
    printf("in range, slow, and no more than a pixel from every place within a day\n");

    muse_orbit_place(0, RANGE_X, RANGE_Y, &x, &y);
    assert(x == 0 && y == 0);
    muse_orbit_place(start, 0, 0, &x, &y);
    assert(x == 0 && y == 0);
    printf("no room, no movement\n");
    return 0;
}
