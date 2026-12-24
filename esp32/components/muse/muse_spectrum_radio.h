/* The ESP32-S3's radio as a receiver of raw samples (muse_spectrum_radio.c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MUSE_SPECTRUM_SAMPLES 15360   /* whole slices of the signal maths, short of the radio's 16,384 */

/* Tunes it to MUSE_SPECTRUM_CENTRE_KHZ with its gain fixed. It never transmits. False: it didn't lock or answer. */
bool muse_spectrum_radio_start(void);

/* One snapshot, 0.2 ms with this core's interrupts off. NULL: the radio didn't deliver it. Good until the next. */
const uint32_t *muse_spectrum_radio_capture(void);
