#pragma once

/*
 * The apps menu's swipes, pure C (tests/test_nav.py),
 * for CONFIG_MUSE_APPS_NAV. Coordinates are LVGL's, which follow the screen's turn.
 *
 * A swipe counts once the finger has crossed its distance threshold,
 * at least twice as far as sideways; it doesn't wait for the lift. A move past
 * the touch slop the other way, or mostly sideways, gives the touch back.
 *   FACE: up, from anywhere (the caller decides whether the face allows it): OPEN;
 *         down, from anywhere: QUICK (Quick Settings).
 *   SHADE: up or right: CLOSE (Quick Settings goes).
 *   APP:  up, from the bottom MUSE_NAV_EDGE_PX only: HOME. A touch first read late, after a long redraw, counts
 *         from where it was at the swipe's speed when a read was due.
 *   MENU: right anywhere or down from the top: CLOSE.
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_NAV_EDGE_PX 40   /* about 3 mm at this panel's ~314 ppi */
#define MUSE_NAV_TRIGGER_PX 80
#define MUSE_NAV_FACE_PX 48   /* vertical swipes on the face and shade compete with no scrolling */

typedef enum { MUSE_NAV_FACE, MUSE_NAV_APP, MUSE_NAV_MENU, MUSE_NAV_SHADE } muse_nav_mode_t;
typedef enum { MUSE_NAV_NONE, MUSE_NAV_OPEN, MUSE_NAV_HOME, MUSE_NAV_CLOSE, MUSE_NAV_QUICK } muse_nav_result_t;

typedef struct {
    int16_t x0, y0;
    int16_t above;   /* APP: how far above the edge's band it was first seen, 0 in it */
    uint8_t mode;
    bool armed, list_at_top;
} muse_nav_touch_t;

/* A touch went down at (x, y) on a screen screen_h tall. */
void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, int x, int y, int screen_h, bool list_at_top);
/* The finger is at (x, y), held_ms after its first read, which came late_ms late (muse_touch_timing): the touch's
 * result, once; NONE otherwise. */
muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y, int held_ms, int late_ms);
