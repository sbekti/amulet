/* esp-dsp's 16-bit transform for this computer, step for step as dsps_fft2r_sc16_aes3.S does it: each product loses its low
 * 16 bits without rounding, and sums stop at the ends. */
#pragma once

#include <math.h>
#include <stdint.h>

typedef int esp_err_t;
#define ESP_OK 0

static int16_t *s_dsp_table;

static inline esp_err_t dsps_fft2r_init_sc16(int16_t *table, int n)
{
    for (int i = 0; i < n / 2; i++) {
        int at = 0;
        for (int bit = 1; bit < n / 2; bit *= 2) at = at * 2 + !!(i & bit);
        table[2 * at] = (int16_t)lrint(32767 * cos(2 * 3.14159265358979 * i / n));
        table[2 * at + 1] = (int16_t)lrint(32767 * sin(2 * 3.14159265358979 * i / n));
    }
    s_dsp_table = table;
    return ESP_OK;
}

static inline int16_t dsp_stop(int x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

static inline esp_err_t dsps_fft2r_sc16(int16_t *z, int n)
{
    for (int half = n / 2, groups = 1; half; half /= 2, groups *= 2) {
        for (int g = 0; g < groups; g++) {
            int c = s_dsp_table[2 * g], s = s_dsp_table[2 * g + 1];
            for (int16_t *a = z + 4 * g * half, *b = a + 2 * half, *end = b; a < end; a += 2, b += 2) {
                int re = (b[0] * c + b[1] * s) >> 16, im = (b[1] * c - b[0] * s) >> 16;
                int are = a[0] * 32767 >> 16, aim = a[1] * 32767 >> 16;
                a[0] = dsp_stop(are + re), a[1] = dsp_stop(aim + im);
                b[0] = dsp_stop(are - re), b[1] = dsp_stop(aim - im);
            }
        }
    }
    return ESP_OK;
}
