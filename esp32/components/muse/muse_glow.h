#pragma once

/*
 * The charm's sign that the microphone is on, where other boards have the mic ring: a glow along the screen's edge.
 * Two ribbons of light run around it in opposite directions and swell with the voice. Each is lit in a warm, a white
 * and a cool color, a little apart, so it looks like light in glass.
 *
 * It is painted on each picture on its way to the panel. All of its memory is taken by muse_glow_start() and given
 * back by muse_glow_stop(). LVGL's task only, or the send task while LVGL's waits for it.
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

/* All that it can light, to redraw for a step: box i, its ends exclusive. */
void muse_glow_box(int i, int *x0, int *y0, int *x1, int *y1);

/* Paints it on rows y to y + rows - 1, columns x to x + w - 1 of the screen (RGB565, `swapped` in the panel's byte
 * order), stride bytes a row. Nothing while it is off. */
void muse_glow_paint(uint8_t *pixels, int stride, int x, int y, int w, int rows, bool swapped);
