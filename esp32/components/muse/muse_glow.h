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
 * All of its memory is taken from muse_glow_start() on and given back by muse_glow_stop(). LVGL's task only, but for
 * muse_glow_paint_sent().
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_GLOW_BOXES 4

/* For a panel of 480 x 480 with corners of 70. False without memory. Takes its first step before it is painted. */
bool muse_glow_start(void);
void muse_glow_stop(void);
bool muse_glow_on(void);

/* The light `ms` after the start, for a voice of `level` (0 to 255). It shines behind what isn't black, or `over` it. */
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
/* It fits, so muse_glow_send() can draw. */
bool muse_glow_kept(void);
/* Paints the light on what LVGL drew. */
void muse_glow_paint(uint8_t *pixels, int stride, int x, int y, int w, int rows);

typedef void (*muse_glow_fill_t)(uint8_t *dst, int stride, int row, int rows, void *arg);
/* Draws the edge with muse_board_t.draw_frame. How many pixels it sent. */
int muse_glow_send(void (*draw)(int x1, int y1, int x2, int y2, int rows, muse_glow_fill_t fill, void *arg));
/* The light on a picture that goes to the panel without LVGL, on the send task. On muse_glow_send()'s it is the glow. On
 * another's, such as a slide's, it is the same all around, which takes hardly any time. */
void muse_glow_paint_sent(uint8_t *pixels, int stride, int x, int y, int w, int rows);
