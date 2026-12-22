#include "muse_music_bars.h"

#include <math.h>

#define PI 3.14159265f
#define TOP_HZ 16000
#define LOG_SHARE 0.91f     /* of the scale, the rest is linear, as Winamp's: else the low bars share their notes */
#define QUIET_DB (-60.0f)   /* an empty bar, of full scale */
#define RANGE_DB 48.0f
#define TILT_DB 1.3f        /* more for each bar up: music has less there */

enum { N = MUSE_MUSIC_BARS_SAMPLES, HALF = N / 2 };

typedef struct { float re, im; } complex_t;

static complex_t times(complex_t a, complex_t b)
{
    return (complex_t){ a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re };
}

/* HALF points, in place. */
static void fft(complex_t *z)
{
    for (int i = 1, j = 0; i < HALF; i++) {
        int bit = HALF / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) {
            complex_t swapped = z[i];
            z[i] = z[j];
            z[j] = swapped;
        }
    }
    for (int size = 1; size < HALF; size *= 2) {
        const complex_t step = { cosf(PI / size), -sinf(PI / size) };
        complex_t turn = { 1, 0 };
        for (int k = 0; k < size; k++, turn = times(turn, step)) {
            for (int i = k; i < HALF; i += 2 * size) {
                complex_t a = z[i], b = times(z[i + size], turn);
                z[i] = (complex_t){ a.re + b.re, a.im + b.im };
                z[i + size] = (complex_t){ a.re - b.re, a.im - b.im };
            }
        }
    }
}

void muse_music_bars(float samples[N], int hz, uint8_t bars[MUSE_MUSIC_BARS])
{
    complex_t *z = (complex_t *)samples;   /* two samples a point: half the work and the memory */
    for (int i = 0; i < N; i++) samples[i] *= 0.5f - 0.5f * cosf(2 * PI * i / N);
    fft(z);

    const int top = hz > 2 * TOP_HZ ? TOP_HZ * N / hz : HALF;
    const float ratio = powf(top, 1.0f / MUSE_MUSIC_BARS);
    float low = 1;
    for (int bar = 0, k = 1; bar < MUSE_MUSIC_BARS; bar++) {
        low *= ratio;
        int end = (int)(LOG_SHARE * low + (1 - LOG_SHARE) * top * (bar + 1) / MUSE_MUSIC_BARS);
        float most = 1e-9f;
        for (; k < end; k++) {   /* the two halves taken apart again */
            complex_t a = z[k], b = { z[HALF - k].re, -z[HALF - k].im };
            complex_t odd = times((complex_t){ a.re - b.re, a.im - b.im }, (complex_t){ -sinf(PI * k / HALF), -cosf(PI * k / HALF) });
            float re = (a.re + b.re + odd.re) / 2, im = (a.im + b.im + odd.im) / 2;
            most = fmaxf(most, re * re + im * im);
        }
        float db = 10 * log10f(most) - 20 * log10f(32768.0f * N / 4);   /* N / 4: a sine's, in this window */
        float level = (db - QUIET_DB + TILT_DB * bar) * 100 / RANGE_DB;
        bars[bar] = (uint8_t)fminf(fmaxf(level, 0), 100);
    }
}
