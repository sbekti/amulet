#include "muse_spectrum_dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "dsps_fft2r.h"

#define PI 3.14159265f
#define SCALE ((float)(N / GAIN) * (N / GAIN))   /* the transform's halving at each step, taken back: power in the converter's steps */
#define BUSY 16.0f              /* 12 dB over the noise: a strong router's spill doesn't count on the channels past it */
#define STEPS 64.0f             /* more than the converter's and the transform's own steps make in a bin: any noise is above it */
#define LOUD 10000.0f           /* what may hide the noise: far more than an empty snapshot can show */
#define NOISE_RISE 1.0001f      /* a snapshot, so a band that is full for a minute still counts as full */

enum {
    N = MUSE_SPECTRUM_FFT, GAIN = 64,   /* a sample's 10 bits, in the transform's 16 */ LEVELS = MUSE_SPECTRUM_LEVELS,
    SLICE = 4,                  /* transforms: 12.8 us, shorter than nearly every packet */
    MAX_SLICES = 16,            /* in a snapshot, whose most is 16,380 samples */
    PRACTICE = 256,             /* transforms of noise, to learn what the transform adds to it */
    WIFI_HALF = 26, ZIGBEE_HALF = 3,   /* bins: the middle 16 and 2 MHz of a channel */
    CHANNELS = MUSE_SPECTRUM_CHANNELS + MUSE_SPECTRUM_ZIGBEE,
    DENSITY_MOST = 2048,        /* snapshots: about half a minute */
};

static int i_of(uint32_t word) { return (int32_t)(word << 22) >> 22; }
static int q_of(uint32_t word) { return (int32_t)(word << 12) >> 22; }

/* The levels a channel covers: Wi-Fi's 13, then Zigbee's 16. */
static void channel_levels(int c, int *from, int *to)
{
    const bool wifi = c < MUSE_SPECTRUM_CHANNELS;
    const int khz = wifi ? 2412000 + 5000 * c : 2405000 + 5000 * (c - MUSE_SPECTRUM_CHANNELS), half = wifi ? WIFI_HALF : ZIGBEE_HALF;
    const int middle = LEVELS / 2 + (khz - MUSE_SPECTRUM_CENTRE_KHZ) * N / MUSE_SPECTRUM_RATE_KHZ;
    *from = middle < half ? 0 : middle - half;
    *to = middle + half > LEVELS - 1 ? LEVELS - 1 : middle + half;
}

/* Rounded, from 0. The logarithm is a parabola between powers of two: within 0.03 dB, and far faster than log10f(). */
static uint8_t decibels(float ratio)
{
    if (!(ratio > 1)) return 0;
    union { float f; uint32_t bits; } x = { .f = ratio };
    const int exponent = (int)(x.bits >> 23) - 127;
    x.bits = (x.bits & 0x7fffff) | 127u << 23;
    const float db = 3.0103f * (exponent + (2.0246656f - 0.34484843f * x.f) * x.f - 1.6748776f);
    return db < 0 ? 0 : db > 255 ? 255 : (uint8_t)(db + 0.5f);
}

static int by_size(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* Into 16 bits. */
static inline int fit(int x)
{
#ifdef __XTENSA__
    __asm__("clamps %0, %0, 15" : "+a"(x));   /* once for every number that comes in */
    return x;
#else
    return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
#endif
}

/* The means are GAIN times a sample. */
static void transform(const muse_spectrum_t *s, const uint32_t samples[N], int i_mean, int q_mean, int16_t z[2 * N])
{
    for (int i = 0; i < N; i++) {
        z[2 * i] = (int16_t)((fit(i_of(samples[i]) * GAIN - i_mean) * s->window[i] + (1 << 14)) >> 15);
        z[2 * i + 1] = (int16_t)((fit(q_of(samples[i]) * GAIN - q_mean) * s->window[i] + (1 << 14)) >> 15);
    }
    dsps_fft2r_sc16(z, N);
}

void muse_spectrum_init(muse_spectrum_t *s, uint16_t (*density)[LEVELS])
{
    memset(s, 0, sizeof(*s));
    s->density = density;
    dsps_fft2r_init_sc16(s->turns, N);
    for (int i = 0; i < N; i++) s->window[i] = (int16_t)(16383.5f - 16383.5f * cosf(2 * PI * i / N));   /* Hann's */
    for (int i = 0; i < LEVELS; i++) {   /* the radio mirrors the band: the transform's first half is the lower one */
        int bin = (LEVELS / 2 - i) & (N - 1);
        for (int bit = 1; bit < N; bit *= 2) s->place[i] = s->place[i] * 2 + !!(bin & bit);   /* it leaves the bins in this order */
    }
    /* It drops the low bits of each product: that adds the same to every transform, a bump in the middle of the band, and
     * takes some of the noise away. */
    int sums[LEVELS][2] = { 0 };
    float power = 0;
    uint32_t noise = 1;
    for (int t = 0; t < PRACTICE; t++) {
        uint32_t samples[N];
        for (int i = 0; i < N; i++) {
            noise ^= noise << 13, noise ^= noise >> 17, noise ^= noise << 5;
            int re = __builtin_popcount(noise & 0xffff) - 8, im = __builtin_popcount(noise >> 16) - 8;   /* as loud as the radio's */
            samples[i] = (re & 0x3ff) | (im & 0x3ff) << 10;
        }
        int16_t z[2 * N] __attribute__((aligned(16)));
        transform(s, samples, 0, 0, z);
        for (int i = 0; i < LEVELS; i++) {
            int re = z[2 * s->place[i]], im = z[2 * s->place[i] + 1];
            sums[i][0] += re, sums[i][1] += im;
            power += (float)(re * re + im * im) / PRACTICE;
        }
    }
    for (int i = 0; i < LEVELS; i++) {
        for (int k = 0; k < 2; k++) {
            float mean = (float)sums[i][k] / PRACTICE;
            power -= mean * mean;
            s->added[i][k] = (int16_t)lroundf(mean);
        }
    }
    s->lost = 2 * 4 * N * 0.375f * LEVELS / (power * SCALE);   /* what went in, by its variance of 4 and the window, for what came out */
}

/* A tenth of the bins are quieter than this. That is the noise, wherever the signals are, unless they fill the band: then
 * it is what it was. False if the snapshot is of nothing: a radio that works always has some noise. */
static bool follow_noise(float was, float lost, muse_spectrum_snapshot_t *heard)
{
    float sorted[LEVELS];
    memcpy(sorted, heard->power, sizeof(sorted));
    qsort(sorted, LEVELS, sizeof(sorted[0]), by_size);
    float quiet = sorted[LEVELS / 10] * lost;
    heard->noise = was;
    if (quiet < STEPS) return was && sorted[LEVELS - 1] > LOUD;   /* a signal past the converter's ends hides the noise */
    heard->noise = was && was * NOISE_RISE < quiet ? was * NOISE_RISE : quiet;
    return true;
}

bool muse_spectrum_hear(const muse_spectrum_t *s, const uint32_t *samples, int count, muse_spectrum_snapshot_t *heard)
{
    int slices = count / (N * SLICE);
    if (slices > MAX_SLICES) slices = MAX_SLICES;
    if (!slices) return false;
    count = slices * N * SLICE;
    int i_sum = 0, q_sum = 0;
    for (int i = 0; i < count; i++) i_sum += i_of(samples[i]), q_sum += q_of(samples[i]);
    const int i_mean = i_sum * GAIN / count, q_mean = q_sum * GAIN / count;   /* the receiver's own offset */

    float channels[MAX_SLICES][CHANNELS];   /* sums, as in_slice: divided once, at the end */
    *heard = (muse_spectrum_snapshot_t){ .slices = slices };
    for (int slice = 0; slice < slices; slice++) {
        float in_slice[LEVELS] = { 0 };
        for (int t = 0; t < SLICE; t++, samples += N) {
            int16_t z[2 * N] __attribute__((aligned(16)));
            transform(s, samples, i_mean, q_mean, z);
            for (int i = 0; i < LEVELS; i++) {
                const int16_t *bin = z + 2 * s->place[i];
                int re = bin[0] - s->added[i][0], im = bin[1] - s->added[i][1];
                in_slice[i] += (float)((uint32_t)(re * re) + (uint32_t)(im * im));
            }
        }
        for (int i = 0; i < LEVELS; i++) heard->power[i] += in_slice[i];
        for (int c = 0; c < CHANNELS; c++) {
            int from, to;
            channel_levels(c, &from, &to);
            float sum = 0;
            for (int i = from; i <= to; i++) sum += in_slice[i];
            channels[slice][c] = sum * SCALE / (SLICE * (to - from + 1));
        }
    }
    for (int i = 0; i < LEVELS; i++) heard->power[i] *= SCALE / (SLICE * slices);
    if (!follow_noise(s->noise, s->lost, heard)) return false;
    for (int slice = 0; slice < slices; slice++) {
        for (int c = 0; c < CHANNELS; c++) heard->busy[c] += channels[slice][c] > heard->noise * BUSY;
    }
    for (int i = 0; i < LEVELS; i++) heard->level[i] = decibels(heard->power[i] / heard->noise);
    return true;
}

void muse_spectrum_add(muse_spectrum_t *s, const muse_spectrum_snapshot_t *heard)
{
    s->noise = heard->noise;
    for (int i = 0; i < LEVELS; i++) {
        s->power[i] += heard->power[i];
        if (s->strongest[i] < heard->level[i]) s->strongest[i] = heard->level[i];
    }
    for (int c = 0; c < CHANNELS; c++) s->busy[c] += heard->busy[c];
    s->slices += heard->slices;
    s->snapshots++;
    if (!s->density) return;
    for (int i = 0; i < LEVELS; i++) {
        int db = heard->level[i] < MUSE_SPECTRUM_DENSITY_DB ? heard->level[i] : MUSE_SPECTRUM_DENSITY_DB - 1;
        s->density[db][i]++;
    }
    if (++s->counted == DENSITY_MOST) {
        s->counted /= 2;
        for (int db = 0; db < MUSE_SPECTRUM_DENSITY_DB; db++) for (int i = 0; i < LEVELS; i++) s->density[db][i] /= 2;
    }
}

bool muse_spectrum_take(muse_spectrum_t *s, muse_spectrum_sweep_t *sweep)
{
    if (!s->slices) return false;
    memcpy(sweep->level, s->strongest, sizeof(sweep->level));
    for (int i = 0; i < LEVELS; i++) sweep->average[i] = decibels(s->power[i] / (s->snapshots * s->noise));
    for (int c = 0; c < CHANNELS; c++) {
        uint8_t percent = (uint8_t)((s->busy[c] * 100 + s->slices / 2) / s->slices);
        if (c < MUSE_SPECTRUM_CHANNELS) sweep->busy[c] = percent;
        else sweep->zigbee[c - MUSE_SPECTRUM_CHANNELS] = percent;
    }
    memset(s->strongest, 0, sizeof(s->strongest));
    memset(s->power, 0, sizeof(s->power));
    memset(s->busy, 0, sizeof(s->busy));
    s->slices = s->snapshots = 0;
    return true;
}

void muse_spectrum_take_density(const muse_spectrum_t *s, muse_spectrum_density_t density)
{
    for (int row = 0; row < MUSE_SPECTRUM_DENSITY_DB; row++) {
        const uint16_t *counts = s->density[MUSE_SPECTRUM_DENSITY_DB - 1 - row];
        for (int i = 0; i < LEVELS; i++) density[row][i] = counts[i] ? (uint8_t)(255 * sqrtf((float)counts[i] / s->counted)) : 0;
    }
}
