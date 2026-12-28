#pragma once

/*
 * The charm's sign that the microphone is on, where other boards have the mic ring: a glow along the screen's edge.
 * Two ribbons of light run around it in opposite directions. Each is lit in a warm, a white and a cool color, a little
 * apart, so it looks like light in glass. A voice raises their crests and hurries them on: what it says runs from the
 * Talk button around both sides to the far corner.
 *
 * The edge goes to the panel without LVGL, in windows. For that the glow keeps what LVGL drew under it, in tiles, and
 * only those that aren't black. Where that doesn't fit, LVGL draws the edge each time and the glow is painted on it.
 *
 * All of its memory is taken from muse_glow_start() on and given back by muse_glow_stop(). From one task at a time
 * (muse_glow_task.h).
 */

#include <stdbool.h>
#include <stdint.h>

#include "muse_board_win.h"

#define MUSE_GLOW_BOXES 4

/* For a panel of 480 x 480 with corners of 70, which shows the screen turned by so many quarters. `ms` is the time. False
 * without memory. Takes its first step before it is painted. */
bool muse_glow_start(uint32_t ms, int quarter_turns);
void muse_glow_stop(void);
bool muse_glow_on(void);

/* The light at the time `ms`, for a voice of `level` (0 to 255). It shines behind what isn't black, or `over` it. */
void muse_glow_step(uint32_t ms, int level, bool over);
/* One that doesn't move. */
void muse_glow_still(bool over);

/* All that it can light, for LVGL to redraw: box i, its ends exclusive. */
void muse_glow_box(int i, int *x0, int *y0, int *x1, int *y1);

/* Below, pixels hold rows y to y + rows - 1, columns x to x + w - 1 of the screen (RGB565 in the panel's byte order),
 * stride bytes a row. Each does nothing while the glow is off. */

/* Forgets what is under the glow, before LVGL draws all of its boxes again. */
void muse_glow_forget(void);
/* Keeps what LVGL drew there. */
void muse_glow_keep(const uint8_t *pixels, int stride, int x, int y, int w, int rows);
/* It fits, and nothing went over it, so muse_glow_render() can draw. */
bool muse_glow_kept(void);
/* Another picture went over it (muse_glow_paint_plain): LVGL has to draw all of the boxes again. */
bool muse_glow_covered(void);
/* Paints the light on what LVGL drew. */
void muse_glow_paint(uint8_t *pixels, int stride, int x, int y, int w, int rows);

/* The edge, ready for the panel: parts 0 to MUSE_GLOW_PARTS - 1, in this order for each step. Draws one into dst, which
 * has room for MUSE_GLOW_PART_BYTES. Its window, an empty one unless muse_glow_kept(). */
#define MUSE_GLOW_PARTS 24
#define MUSE_GLOW_PART_BYTES (88 * 40 * 2)
muse_board_win_t muse_glow_render(uint8_t *dst, int part);

/* For another's picture that goes to the panel without LVGL, such as a slide's: a light that is the same all around and
 * takes hardly any time. What is under the glow isn't known from then on. The send task's. */
void muse_glow_paint_plain(uint8_t *pixels, int stride, int x, int y, int w, int rows);
