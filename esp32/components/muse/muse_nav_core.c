#include "muse_nav_core.h"

#include <stdlib.h>

#include "muse_swipe.h"

void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, bool pull, int x, int y, int screen_h)
{
    *t = (muse_nav_touch_t){ .x0 = (int16_t)x, .y0 = (int16_t)y, .screen_h = (int16_t)screen_h, .mode = (uint8_t)mode,
                             .armed = true, .pull = pull };
}

muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y, int held_ms, int late_ms)
{
    if (!t->armed) return MUSE_NAV_NONE;
    int dx = x - t->x0, dy = y - t->y0;
    bool shade = t->mode == MUSE_NAV_SHADE;
    int along = abs(dy), across = abs(dx);
    bool sideways = shade ? dx > 0 : t->mode == MUSE_NAV_FACE;   /* there is a swipe that way */
    if (sideways && across >= MUSE_NAV_TRIGGER_PX && across >= 2 * along) {
        t->armed = false;
        return shade ? MUSE_NAV_BACK : dx < 0 ? MUSE_NAV_LEFT : MUSE_NAV_RIGHT;
    }
    if (across > MUSE_SWIPE_SLOP_PX && across > along && !sideways) {
        t->armed = false;   /* sideways: not this swipe */
        return MUSE_NAV_NONE;
    }
    bool down = dy > 0;
    if (dy <= -MUSE_NAV_SCROLL_PX) t->pull = false;
    if (shade && down) return MUSE_NAV_NONE;
    bool edge = down || t->mode == MUSE_NAV_APP;
    if (along < (edge ? MUSE_NAV_TRIGGER_PX : MUSE_NAV_FACE_PX) || along < 2 * across) return MUSE_NAV_NONE;
    t->armed = false;
    int outside = !edge ? 0 : down ? t->y0 - MUSE_NAV_EDGE_PX + 1 : t->screen_h - MUSE_NAV_EDGE_PX - t->y0;
    if (outside > 0 && along * late_ms <= outside * held_ms) {   /* it began outside the edge */
        int under = t->y0 - MUSE_NAV_BAR_PX;
        return down && t->pull && under >= 0 && along * late_ms <= under * held_ms ? MUSE_NAV_PULL : MUSE_NAV_NONE;
    }
    return down ? MUSE_NAV_QUICK : shade ? MUSE_NAV_CLOSE : edge ? MUSE_NAV_HOME : MUSE_NAV_OPEN;
}
