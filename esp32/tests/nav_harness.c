#include <assert.h>
#include <stdio.h>

#include "muse_nav_core.h"

#define H 480

/* A touch at (x0, y0) that is at (x, y) held ms after its first read, which came late ms late. */
static muse_nav_result_t swipe(muse_nav_mode_t mode, int x0, int y0, int x, int y, int held, int late)
{
    muse_nav_touch_t t;
    muse_nav_down(&t, mode, false, x0, y0, H);
    return muse_nav_move(&t, x, y, held, late);
}

static muse_nav_result_t pull(int x, int y0, int y, int held, int late)
{
    muse_nav_touch_t t;
    muse_nav_down(&t, MUSE_NAV_APP, true, x, y0, H);
    return muse_nav_move(&t, x, y, held, late);
}

int main(void)
{
    muse_nav_touch_t t;
    static const muse_nav_mode_t COVERED[] = { MUSE_NAV_FACE, MUSE_NAV_APP };

    muse_nav_down(&t, MUSE_NAV_APP, false, 240, 470, H);
    assert(muse_nav_move(&t, 240, 400, 0, 0) == MUSE_NAV_NONE);   /* 70 px */
    assert(muse_nav_move(&t, 240, 390, 0, 0) == MUSE_NAV_HOME);   /* 80 px */
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);   /* once */
    assert(swipe(MUSE_NAV_APP, 240, 440, 240, 360, 0, 0) == MUSE_NAV_HOME);   /* the edge's 40 px */
    assert(swipe(MUSE_NAV_APP, 240, 439, 240, 300, 0, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 100, 470, 160, 380, 0, 0) == MUSE_NAV_NONE);   /* 90 up, 60 across */
    assert(swipe(MUSE_NAV_APP, 100, 470, 145, 380, 0, 0) == MUSE_NAV_HOME);   /* twice as far up */
    printf("the home swipe needs the edge, the distance and the angle\n");

    for (int i = 0; i < 2; i++) {
        muse_nav_down(&t, COVERED[i], false, 240, 10, H);
        assert(muse_nav_move(&t, 240, 89, 0, 0) == MUSE_NAV_NONE);
        assert(muse_nav_move(&t, 240, 90, 0, 0) == MUSE_NAV_QUICK);
        assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);   /* once */
        assert(swipe(COVERED[i], 240, 39, 240, 119, 0, 0) == MUSE_NAV_QUICK);
        assert(swipe(COVERED[i], 240, 40, 240, 300, 0, 0) == MUSE_NAV_NONE);
        assert(swipe(COVERED[i], 240, 10, 340, 100, 0, 0) == MUSE_NAV_NONE);   /* 90 down, 100 across */
    }
    printf("Quick Settings comes down from the top edge, on the face as in an app\n");

    /* 80 px in 141 ms, first seen 48 ms after it landed: it began in the edge. */
    assert(swipe(MUSE_NAV_APP, 240, 424, 240, 344, 141, 48) == MUSE_NAV_HOME);
    assert(swipe(MUSE_NAV_APP, 240, 55, 240, 135, 141, 48) == MUSE_NAV_QUICK);
    /* Seen in time, or too slow to have come from the edge. */
    assert(swipe(MUSE_NAV_APP, 240, 424, 240, 344, 141, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 240, 55, 240, 135, 141, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 240, 424, 240, 344, 600, 48) == MUSE_NAV_NONE);
    /* A list's scroll from mid-screen, seen late. */
    assert(swipe(MUSE_NAV_APP, 240, 240, 240, 140, 141, 100) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 240, 240, 240, 340, 141, 100) == MUSE_NAV_NONE);
    printf("a swipe seen late counts from where it landed\n");

    assert(swipe(MUSE_NAV_APP, 240, 475, 242, 474, 0, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 240, 5, 242, 6, 0, 0) == MUSE_NAV_NONE);
    printf("edge tap stays the app's\n");

    assert(swipe(MUSE_NAV_FACE, 240, 300, 240, 253, 0, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_FACE, 240, 300, 240, 252, 0, 0) == MUSE_NAV_OPEN);
    muse_nav_down(&t, MUSE_NAV_FACE, false, 240, 300, H);
    assert(muse_nav_move(&t, 310, 290, 0, 0) == MUSE_NAV_NONE);   /* 70 px sideways first */
    assert(muse_nav_move(&t, 310, 180, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_FACE, false, 240, 300, H);
    assert(muse_nav_move(&t, 240, 304, 0, 0) == MUSE_NAV_NONE);   /* a jitter down first */
    assert(muse_nav_move(&t, 240, 220, 0, 0) == MUSE_NAV_OPEN);
    printf("the face opens the apps on a swipe up, not sideways\n");

    assert(swipe(MUSE_NAV_FACE, 240, 200, 161, 200, 0, 0) == MUSE_NAV_NONE);   /* 79 px */
    assert(swipe(MUSE_NAV_FACE, 240, 200, 160, 200, 0, 0) == MUSE_NAV_LEFT);
    assert(swipe(MUSE_NAV_FACE, 240, 200, 320, 200, 0, 0) == MUSE_NAV_RIGHT);
    assert(swipe(MUSE_NAV_FACE, 240, 200, 340, 249, 0, 0) == MUSE_NAV_RIGHT);
    assert(swipe(MUSE_NAV_FACE, 240, 200, 340, 251, 0, 0) == MUSE_NAV_NONE);   /* not twice as far across */
    muse_nav_down(&t, MUSE_NAV_FACE, false, 240, 200, H);
    assert(muse_nav_move(&t, 200, 200, 0, 0) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 150, 200, 0, 0) == MUSE_NAV_LEFT);
    assert(muse_nav_move(&t, 20, 200, 0, 0) == MUSE_NAV_NONE);   /* once */
    assert(swipe(MUSE_NAV_APP, 240, 200, 100, 200, 0, 0) == MUSE_NAV_NONE);
    assert(swipe(MUSE_NAV_APP, 240, 200, 400, 200, 0, 0) == MUSE_NAV_NONE);
    printf("the face takes a swipe left or right, an app keeps its own\n");

    assert(swipe(MUSE_NAV_SHADE, 240, 400, 240, 352, 0, 0) == MUSE_NAV_CLOSE);
    assert(swipe(MUSE_NAV_SHADE, 240, 10, 240, 300, 0, 0) == MUSE_NAV_NONE);   /* down: nothing */
    assert(swipe(MUSE_NAV_SHADE, 50, 200, 129, 200, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_SHADE, false, 50, 200, H);
    assert(muse_nav_move(&t, 100, 200, 0, 0) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 130, 200, 0, 0) == MUSE_NAV_BACK);
    assert(swipe(MUSE_NAV_SHADE, 200, 200, 100, 200, 0, 0) == MUSE_NAV_NONE);
    printf("Quick Settings closes on a swipe up, or right as back\n");

    /* The apps list at its top. */
    assert(pull(240, 200, 279, 0, 0) == MUSE_NAV_NONE);   /* 79 px */
    assert(pull(240, 200, 280, 0, 0) == MUSE_NAV_PULL);
    assert(pull(240, 90, 170, 0, 0) == MUSE_NAV_PULL);    /* under the top bar */
    assert(pull(240, 89, 300, 0, 0) == MUSE_NAV_NONE);    /* the bar's lower part: neither */
    assert(pull(240, 40, 300, 0, 0) == MUSE_NAV_NONE);
    assert(pull(240, 39, 119, 0, 0) == MUSE_NAV_QUICK);   /* the edge is still the system's */
    assert(pull(240, 110, 190, 141, 48) == MUSE_NAV_NONE);   /* seen late: it began in the bar, */
    assert(pull(240, 60, 140, 141, 48) == MUSE_NAV_QUICK);  /* in the edge, */
    assert(pull(240, 120, 200, 141, 48) == MUSE_NAV_PULL);  /* on the list */
    muse_nav_down(&t, MUSE_NAV_APP, true, 100, 200, H);
    assert(muse_nav_move(&t, 145, 285, 0, 0) == MUSE_NAV_NONE);   /* 85 down, 45 across */
    muse_nav_down(&t, MUSE_NAV_APP, true, 240, 200, H);
    assert(muse_nav_move(&t, 240, 190, 0, 0) == MUSE_NAV_NONE);   /* up first: it scrolls */
    assert(muse_nav_move(&t, 240, 400, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, true, 240, 470, H);
    assert(muse_nav_move(&t, 240, 390, 0, 0) == MUSE_NAV_HOME);
    printf("a pull down closes a list from its top, clear of Quick Settings and of scrolling\n");
    return 0;
}
