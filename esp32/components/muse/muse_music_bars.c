#include "muse_music_bars.h"
#include "muse_fft.h"

#include <math.h>

#define PI 3.14159265f
/* As it is heard: every bar has two of the ear's own filters, on Glasberg and Moore's ERB scale, from about 50 Hz to 16 kHz. */
#define FIRST_ERB 1.9f
#define BAR_ERB 2.0f
#define LOUDNESS 0.3f   /* Stevens's power law: 10 dB more is twice as loud, and twice as high here */

enum { N = MUSE_MUSIC_BARS_SAMPLES, HALF = N / 2 };

static float erb_hz(float erb) { return (powf(10, erb / 21.4f) - 1) / 0.00437f; }

/* How much power near hz counts: BS.1770's K-weighting, by which the loudness of music is measured, and then 1.5 dB more an
 * octave. Music has some 5 dB less an octave; the bars' own widths make up for 3. */
static float weight(float hz)
{
    float square = hz * hz, low_cut = square / (square + 38 * 38), shelf = 1 + 1.51f * square / (square + 1682 * 1682);
    return low_cut * low_cut * shelf * sqrtf(hz / 1000);
}

void muse_music_bars(float samples[N], int hz, uint8_t bars[MUSE_MUSIC_BARS])
{
    const float full = 1.5f * (32768.0f * N / 4) * (32768.0f * N / 4);   /* a full-scale sine's power in this window */
    muse_complex_t *z = (muse_complex_t *)samples;   /* two samples a point: half the work and the memory */
    for (int i = 0; i < N; i++) samples[i] *= 0.5f - 0.5f * cosf(2 * PI * i / N);
    muse_fft(z, HALF);
    for (int bar = 0, k = 1; bar < MUSE_MUSIC_BARS; bar++) {
        float erb = FIRST_ERB + BAR_ERB * bar, power = 0;
        int end = (int)(erb_hz(erb + BAR_ERB) * N / hz + 0.5f);
        for (; k < end && k < HALF; k++) {   /* the two halves taken apart again */
            muse_complex_t a = z[k], b = { z[HALF - k].re, -z[HALF - k].im };
            muse_complex_t odd = muse_complex_times((muse_complex_t){ a.re - b.re, a.im - b.im }, (muse_complex_t){ -sinf(PI * k / HALF), -cosf(PI * k / HALF) });
            float re = (a.re + b.re + odd.re) / 2, im = (a.im + b.im + odd.im) / 2;
            power += re * re + im * im;
        }
        bars[bar] = (uint8_t)fminf(255 * powf(power * weight(erb_hz(erb + BAR_ERB / 2)) / full, LOUDNESS), 255);
    }
}
