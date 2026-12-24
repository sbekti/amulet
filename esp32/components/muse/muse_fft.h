/* A small fast Fourier transform, for the music player's bars and the spectrum. */
#pragma once

typedef struct { float re, im; } muse_complex_t;

static inline muse_complex_t muse_complex_times(muse_complex_t a, muse_complex_t b)
{
    return (muse_complex_t){ a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re };
}

/* n points in place, n a power of two. */
void muse_fft(muse_complex_t *z, int n);
