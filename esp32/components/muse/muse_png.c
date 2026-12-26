#include "muse_png.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "miniz.h"

#define EFFORT (TDEFL_GREEDY_PARSING_FLAG | 32)   /* a third smaller than the least, for 9 ms more */

typedef struct {
    muse_png_put_t put;
    void *to;
    tdefl_compressor z;
    uint8_t row[];   /* the filter's byte, then RGB */
} png_t;

static void be32(uint8_t *out, uint32_t v)
{
    for (int i = 0; i < 4; i++) out[i] = (uint8_t)(v >> (24 - 8 * i));
}

static bool chunk(png_t *p, const char *type, const void *data, size_t len)
{
    uint8_t head[8], end[4];
    be32(head, len);
    memcpy(head + 4, type, 4);
    be32(end, esp_rom_crc32_le(esp_rom_crc32_le(0, head + 4, 4), data, len));
    return p->put(p->to, head, sizeof(head)) && p->put(p->to, data, len) && p->put(p->to, end, sizeof(end));
}

static mz_bool put_compressed(const void *data, int len, void *arg)
{
    return chunk(arg, "IDAT", data, len);
}

static bool put_pixels(png_t *p, const uint16_t *px, int width, int height)
{
    if (tdefl_init(&p->z, put_compressed, p, TDEFL_WRITE_ZLIB_HEADER | EFFORT) != TDEFL_STATUS_OKAY) return false;
    p->row[0] = 0;   /* no filter: they make these pictures larger */
    for (int y = 0; y < height; y++) {
        uint8_t *out = p->row + 1;
        for (int x = 0; x < width; x++, px++) {
            int r = *px >> 11, g = *px >> 5 & 63, b = *px & 31;
            *out++ = r << 3 | r >> 2;
            *out++ = g << 2 | g >> 4;
            *out++ = b << 3 | b >> 2;
        }
        if (tdefl_compress_buffer(&p->z, p->row, out - p->row, TDEFL_NO_FLUSH) != TDEFL_STATUS_OKAY) return false;
    }
    return tdefl_compress_buffer(&p->z, NULL, 0, TDEFL_FINISH) == TDEFL_STATUS_DONE;
}

bool muse_png_write(const uint16_t *pixels, int width, int height, muse_png_put_t put, void *to)
{
    /* The ROM's own PNG function calls malloc(), which it doesn't have with Picolibc. */
    png_t *p = heap_caps_malloc(sizeof(*p) + 1 + 3 * width, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) return false;
    p->put = put;
    p->to = to;
    uint8_t head[13] = { [8] = 8, [9] = 2 };   /* 8 bits of RGB */
    be32(head, width);
    be32(head + 4, height);
    bool ok = put(to, "\x89PNG\r\n\x1a\n", 8) && chunk(p, "IHDR", head, sizeof(head)) && put_pixels(p, pixels, width, height) &&
              chunk(p, "IEND", "", 0);
    heap_caps_free(p);
    return ok;
}
