/*
 * What an avatar's package has besides its renderer (muse_pixel.h): the entry, the table of its functions, and the math
 * functions, which are the firmware's (muse_character.h).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "muse_character.h"

/* As in the firmware, a renderer can leave these out. */
extern uint16_t muse_pixel_cell_rgb565(int x, int y) __attribute__((weak));
__attribute__((weak)) uint32_t muse_pixel_working_accent(void) { return 0; }
__attribute__((weak)) void muse_pixel_set_background(uint32_t rgb) { (void)rgb; }

static const muse_character_math_t *s_math;
float sinf(float x) { return s_math->sin(x); }
float cosf(float x) { return s_math->cos(x); }
float expf(float x) { return s_math->exp(x); }
float floorf(float x) { return s_math->floor(x); }
float sqrtf(float x) { return s_math->sqrt(x); }
float powf(float x, float y) { return s_math->pow(x, y); }
float fmaxf(float a, float b) { return a > b ? a : b; }
float fminf(float a, float b) { return a < b ? a : b; }

static const muse_character_t CHARACTER = {
    .accent = muse_pixel_accent, .working_accent = muse_pixel_working_accent, .render = muse_pixel_render,
    .cell_rgb565 = muse_pixel_cell_rgb565, .set_size = muse_pixel_set_size, .scale = muse_pixel_scale,
    .set_background = muse_pixel_set_background,
};

const muse_character_t *module_main(const muse_character_math_t *math)
{
    s_math = math;
    return &CHARACTER;
}
