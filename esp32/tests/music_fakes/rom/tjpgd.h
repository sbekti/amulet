/* The ROM's TJpgDec, from LVGL's newer one (test_music.py copies it and turns its scaling on): the ROM's types, and its
 * R, G, B order. */
#pragma once
#include "ff.h"
#define jd_prepare newer_prepare
#define jd_decomp newer_decomp
#include "tjpgd.h"
#include "tjpgd.c"
#undef jd_prepare
#undef jd_decomp

static UINT (*s_rom_in)(JDEC *, BYTE *, UINT);
static UINT (*s_rom_out)(JDEC *, void *, JRECT *);
static size_t rom_in(JDEC *jd, uint8_t *out, size_t n) { return s_rom_in(jd, out, (UINT)n); }
static int rom_out(JDEC *jd, void *bitmap, JRECT *r)
{
    uint8_t *p = bitmap;
    for (int n = (r->right - r->left + 1) * (r->bottom - r->top + 1); n--; p += 3) {
        uint8_t b = p[0];
        p[0] = p[2];
        p[2] = b;
    }
    return (int)s_rom_out(jd, bitmap, r);
}
static JRESULT jd_prepare(JDEC *jd, UINT (*in)(JDEC *, BYTE *, UINT), void *pool, UINT size, void *device)
{
    s_rom_in = in;
    return newer_prepare(jd, rom_in, pool, size, device);
}
static JRESULT jd_decomp(JDEC *jd, UINT (*out)(JDEC *, void *, JRECT *), BYTE scale)
{
    s_rom_out = out;
    return newer_decomp(jd, rom_out, scale);
}
