#include <assert.h>
#include <stdio.h>

#include "muse_nav_core.h"

#define H 480

int main(void)
{
    muse_nav_touch_t t;

    muse_nav_down(&t, MUSE_NAV_APP, 240, 470, H, false);
    assert(muse_nav_move(&t, 240, 400) == MUSE_NAV_NONE);   /* 70 px */
    assert(muse_nav_move(&t, 240, 390) == MUSE_NAV_HOME);   /* 80 px */
    assert(muse_nav_move(&t, 240, 300) == MUSE_NAV_NONE);   /* once */
    muse_nav_down(&t, MUSE_NAV_APP, 240, 445, H, false);    /* in the band's 40 px */
    assert(muse_nav_move(&t, 240, 360) == MUSE_NAV_HOME);
    muse_nav_down(&t, MUSE_NAV_APP, 240, 435, H, false);    /* above the band */
    assert(muse_nav_move(&t, 240, 300) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 100, 470, H, false);    /* 90 up, 60 across */
    assert(muse_nav_move(&t, 160, 380) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_APP, 100, 470, H, false);    /* 90 up, 45 across: twice as far up */
    assert(muse_nav_move(&t, 145, 380) == MUSE_NAV_HOME);
    printf("the home swipe needs the edge, the distance and the angle\n");

    muse_nav_down(&t, MUSE_NAV_APP, 240, 475, H, false);
    assert(muse_nav_move(&t, 242, 474) == MUSE_NAV_NONE);
    printf("edge tap stays the app's\n");

    muse_nav_down(&t, MUSE_NAV_APP, 240, 240, H, false);
    assert(muse_nav_move(&t, 240, 40) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 240, H, true);
    assert(muse_nav_move(&t, 240, 40) == MUSE_NAV_NONE);
    printf("mid-screen drag up is nothing\n");

    muse_nav_down(&t, MUSE_NAV_MENU, 240, 100, H, true);
    assert(muse_nav_move(&t, 240, 180) == MUSE_NAV_CLOSE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 100, H, false);   /* the list was scrolled */
    assert(muse_nav_move(&t, 240, 300) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_MENU, 240, 200, H, true);    /* up first, past the slop: given back */
    assert(muse_nav_move(&t, 240, 180) == MUSE_NAV_NONE);
    assert(muse_nav_move(&t, 240, 300) == MUSE_NAV_NONE);
    printf("the list closes only from its top, downward\n");

    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 240, 220) == MUSE_NAV_OPEN);
    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 340, 290) == MUSE_NAV_NONE);   /* sideways first: the pages' */
    assert(muse_nav_move(&t, 340, 180) == MUSE_NAV_NONE);
    muse_nav_down(&t, MUSE_NAV_FACE, 240, 300, H, false);
    assert(muse_nav_move(&t, 240, 400) == MUSE_NAV_NONE);   /* down */
    printf("the face opens on a swipe up, not sideways\n");

    assert(muse_nav_row_opa(240, H) == 255);
    assert(muse_nav_row_opa(0, H) == 90);
    int o = muse_nav_row_opa(48, H);
    assert(o > 90 && o < 255);
    assert(muse_nav_row_opa(H, H) == 90);
    assert(muse_nav_row_opa(-40, H) == 90);   /* scrolled past the edge */
    printf("rows fade at the edges\n");
    return 0;
}
