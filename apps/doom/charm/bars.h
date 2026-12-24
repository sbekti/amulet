/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The two bars, 480 x 60 each, one under the other, 0 to 255. */
void doom_bars_draw(uint8_t *gray, bool menu);

/* module.c: one line in the charm's font, a note's or a name's. Returns its width. */
#define TEXT_WIDE 160
#define TEXT_TALL 34
int doom_text(const char *text, bool note, uint8_t *gray);
