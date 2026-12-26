#pragma once

#include "sdkconfig.h"

#if CONFIG_MUSE_MUSIC
/* Saves the screen as a PNG in the microSD card's Screenshots, on a task of its own. Nothing while one is being saved. Any task. */
void muse_screenshot_take(void);
/* Before a restart or a power-off: up to wait_ms for the one being saved. */
void muse_screenshot_wait(int wait_ms);
/* Why the last one wasn't saved, for the alert, once. NULL: nothing to say. */
const char *muse_screenshot_problem(void);
#else
static inline void muse_screenshot_take(void) {}
static inline void muse_screenshot_wait(int wait_ms) { (void)wait_ms; }
static inline const char *muse_screenshot_problem(void) { return 0; }
#endif
