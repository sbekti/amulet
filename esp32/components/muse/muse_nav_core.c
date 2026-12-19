#include "muse_nav_core.h"

#include <stdlib.h>

#include "muse_swipe.h"

void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, int x, int y, int screen_h, bool list_at_top)
{
    t->x0 = (int16_t)x;
    t->y0 = (int16_t)y;
    t->mode = (uint8_t)mode;
    t->armed = mode == MUSE_NAV_FACE || mode == MUSE_NAV_SHADE || (mode == MUSE_NAV_APP && y >= screen_h - MUSE_NAV_EDGE_PX) ||
               (mode == MUSE_NAV_MENU && list_at_top);
}

muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y)
{
    if (!t->armed) return MUSE_NAV_NONE;
    /* The face takes either way; the others have their one direction. */
    bool down = t->mode == MUSE_NAV_FACE ? y > t->y0 : t->mode == MUSE_NAV_MENU;
    int along = down ? y - t->y0 : t->y0 - y;   /* toward the swipe's direction */
    int across = abs(x - t->x0);
    if (along < -MUSE_SWIPE_SLOP_PX || (across > MUSE_SWIPE_SLOP_PX && across > along)) {
        t->armed = false;   /* the other way, or sideways: not this swipe */
        return MUSE_NAV_NONE;
    }
    if (along < MUSE_NAV_TRIGGER_PX || along < 2 * across) return MUSE_NAV_NONE;
    t->armed = false;
    switch (t->mode) {
    case MUSE_NAV_FACE: return down ? MUSE_NAV_QUICK : MUSE_NAV_OPEN;
    case MUSE_NAV_APP: return MUSE_NAV_HOME;
    default: return MUSE_NAV_CLOSE;   /* the menu's swipe down, the shade's up */
    }
}
