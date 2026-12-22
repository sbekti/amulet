#include <assert.h>
#include <stdio.h>

#include "muse_nav_core.h"

#define H 480

int main(void)
{
    muse_nav_touch_t t;

    muse_nav_down(&t, MUSE_NAV_APP, 240, 470, H, false);
    assert(muse_nav_move(&t, 240, 400, 0, 0) == MUSE_NAV_NONE);   /* 70 px */
    assert(muse_nav_move(&t, 240, 390, 0, 0) == MUSE_NAV_HOME);   /* 80 px */
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);   /* once */
    muse_nav_down(&t, MUSE_NAV_APP, 240, 445, H, false);    /* in the band's 40 px */
    assert(muse_nav_move(&t, 240, 360, 0, 0) == MUSE_NAV_HOME);
    muse_nav_down(&t, MUSE_NAV_APP, 240, 435, H, false);    /* above the band */
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 100, 470, H, false);    /* 90 up, 60 across */
    assert(muse_nav_move(&t, 160, 380, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 100, 470, H, false);    /* 90 up, 45 across: twice as far up */
    assert(muse_nav_move(&t, 145, 380, 0, 0) == MUSE_NAV_HOME);
    printf("the home swipe needs the edge, the distance and the angle\n");

    muse_nav_down(&t, MUSE_NAV_APP, 240, 424, H, false);    /* 170 px in 300 ms, first seen 81 ms after it landed */
    assert(muse_nav_move(&t, 240, 344, 141, 48) == MUSE_NAV_HOME);
    muse_nav_down(&t, MUSE_NAV_APP, 240, 424, H, false);    /* the same, seen in time: it began above the band */
    assert(muse_nav_move(&t, 240, 344, 141, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 240, 424, H, false);    /* seen late, but too slow to have come from the band */
    assert(muse_nav_move(&t, 240, 344, 600, 48) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 240, 240, H, false);    /* a list's scroll from mid-screen, seen late */
    assert(muse_nav_move(&t, 240, 140, 141, 100) == MUSE_NAV_NONE);
    printf("a swipe seen late counts from where it landed\n");

    muse_nav_down(&t, MUSE_NAV_APP, 240, 475, H, false);
    assert(muse_nav_move(&t, 242, 474, 0, 0) == MUSE_NAV_NONE);
    printf("edge tap stays the app's\n");

    muse_nav_down(&t, MUSE_NAV_APP, 240, 240, H, false);
    assert(muse_nav_move(&t, 240, 40, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 240, H, true);
    assert(muse_nav_move(&t, 240, 40, 0, 0) == MUSE_NAV_NONE);
    printf("mid-screen drag up is nothing\n");

    muse_nav_down(&t, MUSE_NAV_MENU, 240, 100, H, true);
    assert(muse_nav_move(&t, 240, 180, 0, 0) == MUSE_NAV_CLOSE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 100, H, false);   /* the list was scrolled */
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 200, H, true);    /* up first, past the slop: given back */
    assert(muse_nav_move(&t, 240, 180, 0, 0) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);
    printf("the list closes only from its top, downward\n");

    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 240, 220, 0, 0) == MUSE_NAV_OPEN);
    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 340, 290, 0, 0) == MUSE_NAV_NONE);   /* sideways first: the pages' */
    assert(muse_nav_move(&t, 340, 180, 0, 0) == MUSE_NAV_NONE);
    printf("the face opens on a swipe up, not sideways\n");

    muse_nav_down(&t, MUSE_NAV_FACE, 240, 100, H, false);
    assert(muse_nav_move(&t, 240, 147, 0, 0) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 240, 148, 0, 0) == MUSE_NAV_QUICK);
    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 240, 304, 0, 0) == MUSE_NAV_NONE);   /* a jitter down first */
    assert(muse_nav_move(&t, 240, 220, 0, 0) == MUSE_NAV_OPEN);
    muse_nav_down(&t, MUSE_NAV_FACE, 240, 100, H, false);
    assert(muse_nav_move(&t, 340, 190, 0, 0) == MUSE_NAV_NONE);   /* 90 down, 100 across */
    printf("a swipe down on the face is Quick Settings\n");

    muse_nav_down(&t, MUSE_NAV_SHADE, 240, 400, H, false);
    assert(muse_nav_move(&t, 240, 352, 0, 0) == MUSE_NAV_CLOSE);
    muse_nav_down(&t, MUSE_NAV_SHADE, 240, 200, H, false);
    assert(muse_nav_move(&t, 240, 300, 0, 0) == MUSE_NAV_NONE);   /* down: nothing */
    printf("Quick Settings closes on a swipe up\n");
    muse_nav_down(&t, MUSE_NAV_MENU, 10, 200, H, false);
    assert(muse_nav_move(&t, 110, 210, 0, 0) == MUSE_NAV_CLOSE);
    assert(muse_nav_move(&t, 200, 210, 0, 0) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_SHADE, 50, 200, H, false);
    assert(muse_nav_move(&t, 129, 200, 0, 0) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 130, 200, 0, 0) == MUSE_NAV_CLOSE);
    return 0;
}
