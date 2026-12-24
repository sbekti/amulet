/* From the radio's raw samples to what the Spectrum app draws. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MUSE_SPECTRUM_CENTRE_KHZ 2442000   /* where the radio is tuned */
#define MUSE_SPECTRUM_RATE_KHZ 80000
#define MUSE_SPECTRUM_FFT 256              /* so a bin is 312.5 kHz */
#define MUSE_SPECTRUM_LEVELS 240           /* the first is 2404.5 MHz: the band's edges are left out */
#define MUSE_SPECTRUM_CHANNELS 13
#define MUSE_SPECTRUM_ZIGBEE 16            /* from its channel 11 */
#define MUSE_SPECTRUM_DENSITY_DB 60

/* As the app reads it. */
typedef struct {
    uint8_t level[MUSE_SPECTRUM_LEVELS];   /* dB above noise: the most since the last one, */
    uint8_t average[MUSE_SPECTRUM_LEVELS]; /* and the average power */
    uint8_t busy[MUSE_SPECTRUM_CHANNELS];  /* percent of the time, for Wi-Fi channels 1 to 13 */
    uint8_t zigbee[MUSE_SPECTRUM_ZIGBEE];  /* and for Zigbee's 11 to 26 */
} muse_spectrum_sweep_t;

/* How often each level occurs: 255 times the square root of its share, a row for each dB, the loudest first. */
typedef uint8_t muse_spectrum_density_t[MUSE_SPECTRUM_DENSITY_DB][MUSE_SPECTRUM_LEVELS];

/* What one snapshot held. */
typedef struct {
    float power[MUSE_SPECTRUM_LEVELS], noise;
    uint8_t level[MUSE_SPECTRUM_LEVELS];
    int slices, busy[MUSE_SPECTRUM_CHANNELS + MUSE_SPECTRUM_ZIGBEE];   /* Wi-Fi's channels, then Zigbee's */
} muse_spectrum_snapshot_t;

typedef struct {
    int16_t turns[MUSE_SPECTRUM_FFT] __attribute__((aligned(16)));   /* the transform's */
    int16_t window[MUSE_SPECTRUM_FFT], added[MUSE_SPECTRUM_LEVELS][2];
    uint8_t place[MUSE_SPECTRUM_LEVELS];   /* of each level, in what the transform makes */
    float lost;                            /* the noise's power, for what the transform leaves of it */
    float noise;                           /* a bin's power without a signal */
    float power[MUSE_SPECTRUM_LEVELS];     /* the snapshots', added up */
    uint8_t strongest[MUSE_SPECTRUM_LEVELS];
    int snapshots, slices, busy[MUSE_SPECTRUM_CHANNELS + MUSE_SPECTRUM_ZIGBEE];
    int counted;                           /* snapshots in the density: at the most, all of it halves, so that old ones fade */
    uint16_t (*density)[MUSE_SPECTRUM_LEVELS];   /* MUSE_SPECTRUM_DENSITY_DB rows from the caller, or NULL */
} muse_spectrum_t;

/* density: zeroed, or NULL to do without. */
void muse_spectrum_init(muse_spectrum_t *s, uint16_t (*density)[MUSE_SPECTRUM_LEVELS]);

/* Works out one snapshot, which takes a while and changes nothing in s: a sample a word, I in bits 0 to 9 and Q in bits 10 to 19, both signed.
 * Their frequency is the tuner's less the signal's. The radio's gain must stay the same. False: it held nothing. */
bool muse_spectrum_hear(const muse_spectrum_t *s, const uint32_t *samples, int count, muse_spectrum_snapshot_t *heard);
void muse_spectrum_add(muse_spectrum_t *s, const muse_spectrum_snapshot_t *heard);

/* What was heard since the last time. False if that is nothing. */
bool muse_spectrum_take(muse_spectrum_t *s, muse_spectrum_sweep_t *sweep);
void muse_spectrum_take_density(const muse_spectrum_t *s, muse_spectrum_density_t density);
