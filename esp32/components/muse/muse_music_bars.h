/* The song's sound as an analyser's bars, low notes to high, as people hear them. */
#pragma once

#include <stdint.h>

#define MUSE_MUSIC_BARS 19
#define MUSE_MUSIC_BARS_SAMPLES 1024   /* 23 ms at 44.1 kHz, so bass notes have bars of their own */

/* How loud the samples at hz sound, 0 to 255 a bar. The samples go: this works in their place. */
void muse_music_bars(float samples[MUSE_MUSIC_BARS_SAMPLES], int hz, uint8_t bars[MUSE_MUSIC_BARS]);
