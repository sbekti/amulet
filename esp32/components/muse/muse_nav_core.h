#pragma once

/*
 * The apps menu's swipes and its rows' edge look, pure C (tests/test_nav.py),
 * for CONFIG_MUSE_APPS_NAV. Coordinates are LVGL's, which follow the screen's turn.
 *
 * A swipe counts once the finger has moved MUSE_NAV_TRIGGER_PX in its direction,
 * at least twice as far as sideways; it doesn't wait for the lift. A move past
 * the touch slop the other way, or mostly sideways, gives the touch back.
 *   FACE: up, from anywhere (the caller decides whether the face allows it): OPEN.
 *   APP:  up, from the bottom MUSE_NAV_EDGE_PX only: HOME.
 *   MENU: down, only when the list was at its top as the touch went down: CLOSE.
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_NAV_EDGE_PX 40   /* about 3 mm at this panel's ~314 ppi */
#define MUSE_NAV_TRIGGER_PX 80

typedef enum { MUSE_NAV_FACE, MUSE_NAV_APP, MUSE_NAV_MENU } muse_nav_mode_t;
typedef enum { MUSE_NAV_NONE, MUSE_NAV_OPEN, MUSE_NAV_HOME, MUSE_NAV_CLOSE } muse_nav_result_t;

typedef struct {
    int16_t x0, y0;
    uint8_t mode;
    bool armed;
} muse_nav_touch_t;

/* A touch went down at (x, y) on a screen screen_h tall. */
void muse_nav_down(muse_nav_touch_t *t, muse_nav_mode_t mode, int x, int y, int screen_h, bool list_at_top);
/* The finger is at (x, y): the touch's result, once; NONE otherwise. */
muse_nav_result_t muse_nav_move(muse_nav_touch_t *t, int x, int y);
/* A list row whose middle is at mid_y: its LVGL transform scale (256 = 100 %) and opacity (0-255).
 * Rows within a fifth of the screen of either edge shrink to 80 % and fade to about 35 % at the edge. */
void muse_nav_row_look(int mid_y, int screen_h, int *scale_256, int *opa);
