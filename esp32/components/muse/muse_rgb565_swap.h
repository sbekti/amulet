/*
 * Swaps the bytes of n RGB565 pixels, in LVGL's place (LV_DRAW_RGB565_SWAP): each image pixel on a panel that takes them
 * swapped goes through it. LVGL's own, compiled for size, loads its masks again for each pair of pixels.
 */
#pragma once

/* Before all else in LVGL's files (CMakeLists.txt), so without a header of its own: some set what the C library offers first. */
__attribute__((optimize("O2"), noinline, unused)) static void muse_rgb565_swap(void *pixels, unsigned n)
{
    typedef __UINT32_TYPE__ __attribute__((may_alias)) pair_t;
    typedef __UINT16_TYPE__ pixel_t;
    pixel_t *one = pixels;
    if (((__UINTPTR_TYPE__)one & 2) && n) {
        *one = __builtin_bswap16(*one);
        one++, n--;
    }
    pair_t *p = (pair_t *)one, *end = p + (n / 2 & ~3u);
    __UINT32_TYPE__ low = 0x00ff00ff;
    __asm__("" : "+r"(low));   /* in a register, not a constant to load */
    for (; p < end; p += 4) {
        __UINT32_TYPE__ a = p[0], b = p[1], c = p[2], d = p[3];
        p[0] = (a & low) << 8 | (a >> 8 & low);
        p[1] = (b & low) << 8 | (b >> 8 & low);
        p[2] = (c & low) << 8 | (c >> 8 & low);
        p[3] = (d & low) << 8 | (d >> 8 & low);
    }
    one = (pixel_t *)p;
    for (n %= 8; n; n--, one++) *one = __builtin_bswap16(*one);
}

#define LV_DRAW_RGB565_SWAP(pixels, n) (muse_rgb565_swap(pixels, n), LV_RESULT_OK)
