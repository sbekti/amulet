#pragma once

/*
 * The system's swipes, pure C (tests/test_nav.py), for CONFIG_MUSE_APPS_NAV. Coordinates are LVGL's, which follow
 * the screen's turn. Going back with a swipe right is each screen's own.
 *
 * A swipe counts once the finger has crossed its distance threshold,
 * at least twice as far as sideways; it doesn't wait for the lift. A move past
 * the touch slop mostly sideways gives the touch back.
 *   Everywhere: down from the top edge: QUICK (Quick Settings).
 *   FACE: up, from anywhere: OPEN (the apps list).
 *   APP (an app, the apps list, Settings): up from the bottom edge: HOME.
 *   SHADE (Quick Settings): up: CLOSE, right: BACK.
 * An edge is MUSE_NAV_EDGE_PX deep. A touch first read late, after a long redraw, counts from where it was at the
 * swipe's speed when a read was due.
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_NAV_EDGE_PX 40   /* about 3 mm at this panel's ~314 ppi */
#define MUSE_NAV_TRIGGER_PX 80
#define MUSE_NAV_FACE_PX 48   /* up on the face and the shade competes with no scrolling */

typedef enum { MUSE_NAV_FACE, MUSE_NAV_APP, MUSE_NAV_SHADE } muse_nav_mode_t;
typedef enum { MUSE_NAV_NONE, MUSE_NAV_OPEN, MUSE_NAV_HOME, MUSE_NAV_QUICK, MUSE_NAV_CLOSE, MUSE_NAV_BACK } muse_nav_result_t;

typedef struct {
    int16_t x0, y0, screen_h;
    uint8_t mode;
    bool armed;
} muse_nav_touch_t;

/* A touch went down at (x, y) on a screen screen_h tall. */
void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, int x, int y, int screen_h);
/* The finger is at (x, y), held_ms after its first read, which came late_ms late (muse_touch_timing): the touch's
 * result, once; NONE otherwise. */
muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y, int held_ms, int late_ms);
