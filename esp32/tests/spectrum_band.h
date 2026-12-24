/* What the charm's radio might hear, as its raw samples (muse_spectrum_dsp.h): noise, Wi-Fi, Bluetooth, a microwave oven and plain
 * tones. The same every time. For the signal maths' test and the Spectrum app's harness. */
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "muse_fft.h"
#include "muse_spectrum_dsp.h"

enum { BAND_SAMPLES = 16380 };   /* 0.2 ms, the most the radio takes at once */
#define BAND_NOISE 2.0           /* of I and of Q, in steps of the radio's converter */
#define BAND_TAU 6.283185307179586

static double band_i[BAND_SAMPLES], band_q[BAND_SAMPLES];
static uint32_t band_words[BAND_SAMPLES];

static double band_chance(void)   /* 0 to 1 */
{
    static uint64_t x = 88172645463325252u;
    x ^= x << 13, x ^= x >> 7, x ^= x << 17;
    return (double)(x >> 11) / 9007199254740992.0;
}

/* The amplitude whose power is db over the noise in the bin it is in, seen through the window (Hann's spreads noise over 1.5 bins). */
static double band_amplitude(double db)
{
    return sqrt(pow(10, db / 10) * 2 * BAND_NOISE * BAND_NOISE * 1.5 / MUSE_SPECTRUM_FFT);
}

static void band_quiet(void)
{
    for (int i = 0; i < BAND_SAMPLES; i++) {
        double size = BAND_NOISE * sqrt(-2 * log(1 - band_chance())), turn = BAND_TAU * band_chance();
        band_i[i] = size * cos(turn);
        band_q[i] = size * sin(turn);
    }
}

/* From sample `from` up to `to`, db over the noise at its middle, wandering up to `wide` kHz either way as FM does. */
static void band_tone(double mhz, double db, double wide, int from, int to)
{
    double size = band_amplitude(db), phase = BAND_TAU * band_chance(), khz = mhz * 1000 - MUSE_SPECTRUM_CENTRE_KHZ, bend = 0;
    for (int i = from; i < to; i++) {
        if (i % 80 == 0) bend = band_chance() < 0.5 ? -wide : wide;   /* Bluetooth's 1 Mb/s */
        phase += BAND_TAU * (khz + bend) / MUSE_SPECTRUM_RATE_KHZ;
        band_i[i] += size * cos(phase);
        band_q[i] += size * sin(phase);
    }
}

/* OFDM, as Wi-Fi sends it: 56 carriers of 312.5 kHz for 4 us at a time, and weak shoulders beside them. db is over the noise in each bin. */
static void band_wifi(int channel, double db, int from, int to)
{
    enum { N = MUSE_SPECTRUM_FFT, GUARD = N / 4, SYMBOL = N + GUARD, USED = 28, SHOULDER = 50 };
    int middle = (2407000 + 5000 * channel - MUSE_SPECTRUM_CENTRE_KHZ) * N / MUSE_SPECTRUM_RATE_KHZ;
    double size = sqrt(2 * BAND_NOISE * BAND_NOISE * pow(10, db / 10) / N);
    muse_complex_t z[N];
    for (int i = from; i < to; i++) {
        int at = (i - from) % SYMBOL;
        if (!at) {
            memset(z, 0, sizeof(z));
            for (int k = -SHOULDER; k <= SHOULDER; k++) {
                double turn = BAND_TAU * band_chance(), out = abs(k) - USED;
                double level = !k ? 0 : out <= 0 ? size : size * pow(10, -(18 + out) / 20);
                int bin = middle + k;
                if (bin < -N / 2 || bin >= N / 2) continue;
                /* A forward transform is an inverse one of the mirrored spectrum. */
                z[-bin & (N - 1)] = (muse_complex_t){ (float)(level * cos(turn)), (float)(level * sin(turn)) };
            }
            muse_fft(z, N);
        }
        muse_complex_t sample = z[(at + N - GUARD) & (N - 1)];
        band_i[i] += sample.re;
        band_q[i] += sample.im;
    }
}

/* An oven's magnetron: one strong line that sweeps some MHz while it is on. */
static void band_oven(double mhz, double sweep, double db)
{
    double size = band_amplitude(db), phase = 0;
    for (int i = 0; i < BAND_SAMPLES; i++) {
        double at = mhz + sweep * sin(BAND_TAU * i / BAND_SAMPLES * 3) - MUSE_SPECTRUM_CENTRE_KHZ / 1000.0;
        phase += BAND_TAU * at * 1000 / MUSE_SPECTRUM_RATE_KHZ;
        band_i[i] += size * cos(phase);
        band_q[i] += size * sin(phase);
    }
}

static uint32_t band_word(double i, double q)
{
    int a = (int)lround(fmax(-512, fmin(511, i))), b = (int)lround(fmax(-512, fmin(511, q)));
    return ((uint32_t)a & 1023) | ((uint32_t)b & 1023) << 10 | 40u << 20;   /* and the gain's number, which isn't a level */
}

/* The snapshot as the radio leaves it: the frequency is the tuner's less the signal's, and it has its own offset. */
static const uint32_t *band_heard(double offset)
{
    for (int i = 0; i < BAND_SAMPLES; i++) band_words[i] = band_word(band_i[i] + offset, -band_q[i] - offset);
    return band_words;
}
