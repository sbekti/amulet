/* From the radio's raw samples to what the Spectrum app draws. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MUSE_SPECTRUM_CENTRE_KHZ 2442000   /* where the radio is tuned */
#define MUSE_SPECTRUM_RATE_KHZ 80000
#define MUSE_SPECTRUM_FFT 256              /* so a bin is 312.5 kHz */
#define MUSE_SPECTRUM_LEVELS 240           /* the first is 2404.5 MHz: the band's edges are left out */
#define MUSE_SPECTRUM_CHANNELS 13

/* As the app reads it. */
typedef struct {
    uint8_t level[MUSE_SPECTRUM_LEVELS];   /* dB above noise */
    uint8_t busy[MUSE_SPECTRUM_CHANNELS];  /* percent of the time, for Wi-Fi channels 1 to 13 */
} muse_spectrum_sweep_t;

/* What one snapshot held. */
typedef struct {
    float power[MUSE_SPECTRUM_LEVELS], noise;
    int slices, busy[MUSE_SPECTRUM_CHANNELS];
} muse_spectrum_snapshot_t;

typedef struct {
    int16_t turns[MUSE_SPECTRUM_FFT] __attribute__((aligned(16)));   /* the transform's */
    int16_t window[MUSE_SPECTRUM_FFT], added[MUSE_SPECTRUM_LEVELS][2];
    uint8_t place[MUSE_SPECTRUM_LEVELS];   /* of each level, in what the transform makes */
    float lost;                            /* the noise's power, for what the transform leaves of it */
    float noise;                           /* a bin's power without a signal */
    float strongest[MUSE_SPECTRUM_LEVELS]; /* each bin's power in the snapshot that had the most */
    int slices, busy[MUSE_SPECTRUM_CHANNELS];
} muse_spectrum_t;

void muse_spectrum_init(muse_spectrum_t *s);

/* Works out one snapshot, which takes a while and changes nothing in s: a sample a word, I in bits 0 to 9 and Q in bits 10 to 19, both signed.
 * Their frequency is the tuner's less the signal's. The radio's gain must stay the same. False: it held nothing. */
bool muse_spectrum_hear(const muse_spectrum_t *s, const uint32_t *samples, int count, muse_spectrum_snapshot_t *heard);
void muse_spectrum_add(muse_spectrum_t *s, const muse_spectrum_snapshot_t *heard);

/* What was heard since the last time. False if that is nothing. */
bool muse_spectrum_take(muse_spectrum_t *s, muse_spectrum_sweep_t *sweep);
