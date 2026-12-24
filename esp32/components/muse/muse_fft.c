#include "muse_fft.h"

#include <math.h>

#define PI 3.14159265f

void muse_fft(muse_complex_t *z, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) {
            muse_complex_t swapped = z[i];
            z[i] = z[j];
            z[j] = swapped;
        }
    }
    int size = 1;
    if (__builtin_ctz(n) % 2) {   /* one step of two, so that steps of four do the rest */
        for (int i = 0; i < n; i += 2) {
            muse_complex_t a = z[i], b = z[i + 1];
            z[i] = (muse_complex_t){ a.re + b.re, a.im + b.im };
            z[i + 1] = (muse_complex_t){ a.re - b.re, a.im - b.im };
        }
        size = 2;
    }
    for (; size < n; size *= 4) {
        const muse_complex_t step = { cosf(PI / (2 * size)), -sinf(PI / (2 * size)) };
        muse_complex_t turn = { 1, 0 };
        for (int k = 0; k < size; k++, turn = muse_complex_times(turn, step)) {
            const muse_complex_t turn2 = muse_complex_times(turn, turn), turn3 = muse_complex_times(turn2, turn);
            for (int i = k; i < n; i += 4 * size) {
                muse_complex_t a = z[i], b = muse_complex_times(z[i + size], turn2);
                muse_complex_t c = muse_complex_times(z[i + 2 * size], turn), d = muse_complex_times(z[i + 3 * size], turn3);
                muse_complex_t p = { a.re + b.re, a.im + b.im }, q = { a.re - b.re, a.im - b.im };
                muse_complex_t u = { c.re + d.re, c.im + d.im }, v = { c.re - d.re, c.im - d.im };
                z[i] = (muse_complex_t){ p.re + u.re, p.im + u.im };
                z[i + size] = (muse_complex_t){ q.re + v.im, q.im - v.re };
                z[i + 2 * size] = (muse_complex_t){ p.re - u.re, p.im - u.im };
                z[i + 3 * size] = (muse_complex_t){ q.re - v.im, q.im + v.re };
            }
        }
    }
}
