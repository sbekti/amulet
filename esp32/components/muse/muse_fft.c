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
    for (int size = 1; size < n; size *= 2) {
        const muse_complex_t step = { cosf(PI / size), -sinf(PI / size) };
        muse_complex_t turn = { 1, 0 };
        for (int k = 0; k < size; k++, turn = muse_complex_times(turn, step)) {
            for (int i = k; i < n; i += 2 * size) {
                muse_complex_t a = z[i], b = muse_complex_times(z[i + size], turn);
                z[i] = (muse_complex_t){ a.re + b.re, a.im + b.im };
                z[i + size] = (muse_complex_t){ a.re - b.re, a.im - b.im };
            }
        }
    }
}
