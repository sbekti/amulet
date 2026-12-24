#include <assert.h>
#include <stdio.h>

#include "muse_ambient_core.h"

#define LOOK(...) muse_ambient_look(&(muse_ambient_in_t){ __VA_ARGS__ })

int main(void)
{
    assert(LOOK(.app_open = 1, .app_ambient = 1) == MUSE_DIM_APP);
    assert(LOOK(.app_open = 1, .app_ambient = 1, .app_keep_awake = 1, .stays_on = 1) == MUSE_DIM_APP);
    printf("an opted-in app dims with its own look\n");

    assert(LOOK(.app_open = 1, .app_keep_awake = 1) == MUSE_DIM_CLOCK);
    assert(LOOK(.app_open = 1, .stays_on = 1) == MUSE_DIM_CLOCK);
    printf("keep-awake apps, or any while the screen stays on, get the clock\n");

    assert(LOOK(.stays_on = 1) == MUSE_DIM_CLOCK);
    printf("a screen that stays on without an app dims to the clock\n");

    assert(LOOK(.app_open = 0) == MUSE_DIM_NONE);
    assert(LOOK(.app_open = 1) == MUSE_DIM_NONE);
    assert(LOOK(.app_ambient = 1) == MUSE_DIM_NONE);       /* a stale wish, no app */
    assert(LOOK(.app_keep_awake = 1) == MUSE_DIM_NONE);
    printf("anything else goes dark\n");

    assert(LOOK(.saver = 1, .app_open = 1, .app_ambient = 1, .app_keep_awake = 1, .stays_on = 1) == MUSE_DIM_NONE);
    printf("Battery Saver is always dark\n");

    assert(muse_ambient_timeout_s(0) == 60 && muse_ambient_timeout_s(30) == 30);
    printf("Never means a minute\n");
    assert(muse_idle_brightness(26, 10, 30, 24) == 26);
    assert(muse_idle_brightness(26, 10, 30, 24.25f) == 18);
    assert(muse_idle_brightness(26, 10, 30, 24.5f) == 10);
    assert(muse_idle_brightness(26, 10, 30, 29.9f) == 10);
    printf("a 30 s timeout dims for its last 6 s\n");

    assert(muse_idle_brightness(26, 10, 10, 8) == 26 && muse_idle_brightness(26, 10, 10, 8.5f) == 10);
    assert(muse_idle_brightness(26, 10, 60, 53) == 26 && muse_idle_brightness(26, 10, 60, 53.5f) == 10);
    assert(muse_idle_brightness(26, 10, 300, 293) == 26 && muse_idle_brightness(26, 10, 300, 293.5f) == 10);
    printf("dim time is a fifth of the timeout, at most 7 s\n");

    assert(muse_idle_brightness(26, 10, 30, 0) == 26);
    assert(muse_idle_brightness(26, 10, 0, 90) == 26);
    assert(muse_idle_brightness(5, 10, 30, 29) == 5);
    printf("no dim without a timeout or below the minimum\n");
    return 0;
}
