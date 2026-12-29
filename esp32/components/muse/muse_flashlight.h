#pragma once

/* The screen as a light, from Quick Settings: white, red for eyes that are used to the dark, or white flashing SOS. It holds the
 * screen on, and goes off by itself, dimmer in its last seconds: a bright, still screen is an OLED's hardest work. Only what
 * needs an answer shows over it. */

#include <stdbool.h>

void muse_flashlight_open(void);    /* LVGL task, as the next two */
void muse_flashlight_close(void);
void muse_flashlight_next(void);    /* white, red, SOS */
/* Its brightness in percent, 0 when it is off. Any task. */
int muse_flashlight_percent(void);
