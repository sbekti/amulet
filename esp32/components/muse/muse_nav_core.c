#include "muse_nav_core.h"

#include <stdlib.h>

#include "muse_swipe.h"

void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, int x, int y, int screen_h, bool list_at_top)
{
    t->x0 = (int16_t)x;
    t->y0 = (int16_t)y;
    t->mode = (uint8_t)mode;
    t->list_at_top = list_at_top;
    int band = screen_h - MUSE_NAV_EDGE_PX;
    t->above = (int16_t)(mode == MUSE_NAV_APP && y < band ? band - y : 0);
    t->armed = true;
}

muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y, int held_ms, int late_ms)
{
    if (!t->armed) return MUSE_NAV_NONE;
    int dx = x - t->x0, dy = y - t->y0;
    if ((t->mode == MUSE_NAV_MENU || t->mode == MUSE_NAV_SHADE) && dx > abs(dy)) {
        if (dx < MUSE_NAV_TRIGGER_PX || dx < 2 * abs(dy)) return MUSE_NAV_NONE;
        t->armed = false;
        return MUSE_NAV_CLOSE;
    }
    bool down = t->mode == MUSE_NAV_FACE ? y > t->y0 : t->mode == MUSE_NAV_MENU;
    int along = down ? y - t->y0 : t->y0 - y;   /* toward the swipe's direction */
    int across = abs(dx);
    if ((t->mode == MUSE_NAV_MENU && !t->list_at_top && along > MUSE_SWIPE_SLOP_PX) ||
        along < -MUSE_SWIPE_SLOP_PX || (across > MUSE_SWIPE_SLOP_PX && across > along)) {
        t->armed = false;   /* the other way, or sideways: not this swipe */
        return MUSE_NAV_NONE;
    }
    int trigger = (t->mode == MUSE_NAV_FACE || t->mode == MUSE_NAV_SHADE) ? MUSE_NAV_FACE_PX : MUSE_NAV_TRIGGER_PX;
    if (along < trigger || along < 2 * across) return MUSE_NAV_NONE;
    t->armed = false;
    if (t->above && along * late_ms <= t->above * held_ms) return MUSE_NAV_NONE;   /* it began above the band */
    switch (t->mode) {
    case MUSE_NAV_FACE: return down ? MUSE_NAV_QUICK : MUSE_NAV_OPEN;
    case MUSE_NAV_APP: return MUSE_NAV_HOME;
    default: return MUSE_NAV_CLOSE;   /* the menu's swipe down, the shade's up */
    }
}
