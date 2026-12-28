#pragma once

#include "muse_board_win.h"

/* The glow is painted on the core that the voice doesn't use, for as long as it shows. LVGL's task starts and stops it. */
void muse_glow_task_start(void);   /* without memory for it, muse_glow_task_render() paints itself */
void muse_glow_task_stop(void);
/* muse_glow_render(), for the send task. Returns once it is done. */
muse_board_win_t muse_glow_task_render(uint8_t *dst, int part);
