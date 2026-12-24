#include "muse_spectrum_dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "muse_fft.h"

#define PI 3.14159265f
#define BUSY 16.0f              /* 12 dB over the noise: a strong router's spill doesn't count on the channels past it */
#define STEPS 16.0f             /* what the converter's own steps make in a bin: any noise is above it */
#define NOISE_RISE 1.0001f      /* a snapshot, so a band that is full for a minute still counts as full */

enum {
    N = MUSE_SPECTRUM_FFT, LEVELS = MUSE_SPECTRUM_LEVELS,
    SLICE = 4,                  /* transforms: 12.8 us, shorter than nearly every packet */
    MAX_SLICES = 16,            /* in a snapshot, whose most is 16,380 samples */
    CHANNEL_HALF = 26,          /* bins: the middle 16 MHz of a channel */
};

static int i_of(uint32_t word) { return (int32_t)(word << 22) >> 22; }
static int q_of(uint32_t word) { return (int32_t)(word << 12) >> 22; }

static int channel_level(int channel)   /* its middle */
{
    int khz = 2407000 + 5000 * channel - MUSE_SPECTRUM_CENTRE_KHZ;
    return LEVELS / 2 + khz * N / MUSE_SPECTRUM_RATE_KHZ;
}

static int by_size(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

void muse_spectrum_init(muse_spectrum_t *s)
{
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < N; i++) s->window[i] = 0.5f - 0.5f * cosf(2 * PI * i / N);   /* Hann's */
}

/* A tenth of the bins are quieter than this. That is the noise, wherever the signals are, unless they fill the band: then
 * it is what it was. False if the snapshot is of nothing: a radio that works always has some noise. */
static bool follow_noise(float was, muse_spectrum_snapshot_t *heard)
{
    float sorted[LEVELS];
    memcpy(sorted, heard->power, sizeof(sorted));
    qsort(sorted, LEVELS, sizeof(sorted[0]), by_size);
    float quiet = sorted[LEVELS / 10];
    heard->noise = was;
    if (quiet < STEPS) return was && sorted[LEVELS - 1] > STEPS;   /* a signal past the converter's ends hides the noise */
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
    const float i_mean = (float)i_sum / count, q_mean = (float)q_sum / count;   /* the receiver's own offset */

    float channels[MAX_SLICES][MUSE_SPECTRUM_CHANNELS];   /* sums, as in_slice: divided once, at the end */
    *heard = (muse_spectrum_snapshot_t){ .slices = slices };
    for (int slice = 0; slice < slices; slice++) {
        float in_slice[LEVELS] = { 0 };
        for (int t = 0; t < SLICE; t++, samples += N) {
            muse_complex_t z[N];
            for (int i = 0; i < N; i++) {
                z[i] = (muse_complex_t){ (i_of(samples[i]) - i_mean) * s->window[i], (q_of(samples[i]) - q_mean) * s->window[i] };
            }
            muse_fft(z, N);
            for (int i = 0; i < LEVELS; i++) {   /* the radio mirrors the band: the transform's first half is the lower one */
                muse_complex_t bin = z[(LEVELS / 2 - i) & (N - 1)];
                in_slice[i] += bin.re * bin.re + bin.im * bin.im;
            }
        }
        for (int i = 0; i < LEVELS; i++) heard->power[i] += in_slice[i];
        for (int c = 0; c < MUSE_SPECTRUM_CHANNELS; c++) {
            int middle = channel_level(c + 1), from = middle - CHANNEL_HALF, to = middle + CHANNEL_HALF;
            if (from < 0) from = 0;
            if (to > LEVELS - 1) to = LEVELS - 1;
            float sum = 0;
            for (int i = from; i <= to; i++) sum += in_slice[i];
            channels[slice][c] = sum / (SLICE * (to - from + 1));
        }
    }
    for (int i = 0; i < LEVELS; i++) heard->power[i] *= 1.0f / (SLICE * slices);
    if (!follow_noise(s->noise, heard)) return false;
    for (int slice = 0; slice < slices; slice++) {
        for (int c = 0; c < MUSE_SPECTRUM_CHANNELS; c++) heard->busy[c] += channels[slice][c] > heard->noise * BUSY;
    }
    return true;
}

void muse_spectrum_add(muse_spectrum_t *s, const muse_spectrum_snapshot_t *heard)
{
    s->noise = heard->noise;
    for (int i = 0; i < LEVELS; i++) if (s->strongest[i] < heard->power[i]) s->strongest[i] = heard->power[i];
    for (int c = 0; c < MUSE_SPECTRUM_CHANNELS; c++) s->busy[c] += heard->busy[c];
    s->slices += heard->slices;
}

bool muse_spectrum_take(muse_spectrum_t *s, muse_spectrum_sweep_t *sweep)
{
    if (!s->slices) return false;
    for (int i = 0; i < LEVELS; i++) {
        float db = 10 * log10f(fmaxf(s->strongest[i] / s->noise, 1));
        sweep->level[i] = (uint8_t)fminf(db + 0.5f, 255);
        s->strongest[i] = 0;
    }
    for (int c = 0; c < MUSE_SPECTRUM_CHANNELS; c++) {
        sweep->busy[c] = (uint8_t)((s->busy[c] * 100 + s->slices / 2) / s->slices);
        s->busy[c] = 0;
    }
    s->slices = 0;
    return true;
}
