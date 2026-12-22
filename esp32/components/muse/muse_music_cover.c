#include "muse_music_cover.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "rom/tjpgd.h"

#define POOL 4096        /* the decoder's, over the 3100 bytes it needs */
#define BAND 20          /* rows of the square a row of its blocks touches, and more: 16 at most, one shared at each end */
#define BRIGHTNESS 77    /* of 256: white stays dark enough for the secondary text on it, 5:1 */

typedef struct {
    FIL *file;
    muse_music_part_t part;
    uint16_t *px;
    bool (*go_on)(void *);
    void *arg;
    int side, left, top;   /* the square cut out of the decoded picture */
    int size;              /* the square made of it */
    int row;               /* the first one still in sum */
    struct { uint16_t r, g, b, n; } sum[BAND][MUSE_MUSIC_COVER_PX];
    uint8_t pool[POOL];
} cover_t;

static UINT cover_in(JDEC *jd, BYTE *out, UINT n)
{
    cover_t *c = jd->device;
    return c->go_on(c->arg) ? muse_music_part_read(c->file, &c->part, out, n) : 0;
}

/* A dark picture has few of RGB565's levels: an ordered pattern of 4 x 4 hides their edges. */
static uint16_t shade(int sum, int n, int bits, int pattern)
{
    int v = n ? sum * BRIGHTNESS / n : 0;           /* 0 to 255 * 256 */
    v = (v >> (8 - bits)) + pattern * 16;           /* in 256ths of a level */
    int most = (1 << bits) - 1;
    return (uint16_t)(v >> 8 > most ? most : v >> 8);
}

/* The rows before `end` are whole. */
static void finish_rows(cover_t *c, int end)
{
    static const uint8_t PATTERN[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (; c->row < end; c->row++) {
        typeof(c->sum[0][0]) *sum = c->sum[c->row % BAND];
        uint16_t *px = c->px + c->row * c->size;
        for (int x = 0; x < c->size; x++) {
            int p = PATTERN[c->row & 3][x & 3];
            px[x] = (uint16_t)(shade(sum[x].r, sum[x].n, 5, p) << 11 | shade(sum[x].g, sum[x].n, 6, p) << 5 |
                               shade(sum[x].b, sum[x].n, 5, p));
        }
        memset(sum, 0, sizeof(c->sum[0]));
    }
}

/* A block, left to right and top to bottom: each of its pixels adds to the one it falls in. */
static UINT cover_out(JDEC *jd, void *bitmap, JRECT *r)
{
    cover_t *c = jd->device;
    const uint8_t *rgb = bitmap;
    if (r->top > c->top) finish_rows(c, (r->top - c->top) * c->size / c->side);
    for (int y = r->top - c->top; y <= r->bottom - c->top; y++) {
        for (int x = r->left - c->left; x <= r->right - c->left; x++, rgb += 3) {
            if (x < 0 || y < 0 || x >= c->side || y >= c->side) continue;
            typeof(c->sum[0][0]) *sum = &c->sum[y * c->size / c->side % BAND][x * c->size / c->side];
            sum->r += rgb[0];
            sum->g += rgb[1];
            sum->b += rgb[2];
            sum->n++;
        }
    }
    return 1;
}

int muse_music_cover_decode(FIL *file, muse_music_part_t part, uint16_t *px, bool (*go_on)(void *), void *arg)
{
    cover_t *c = heap_caps_calloc(1, sizeof(*c), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    JDEC jd = { 0 };   /* the ROM's decoder doesn't clear it */
    int size = 0;
    if (!c) return 0;
    c->file = file;
    c->part = part;
    c->px = px;
    c->go_on = go_on;
    c->arg = arg;
    if (jd_prepare(&jd, cover_in, c->pool, POOL, c) == JDR_OK && jd.width && jd.height) {
        int side = (int)(jd.width < jd.height ? jd.width : jd.height), scale = 0;
        while (scale < 3 && side >> (scale + 1) >= MUSE_MUSIC_COVER_PX) scale++;
        c->side = side >> scale;
        c->left = ((int)(jd.width >> scale) - c->side) / 2;
        c->top = ((int)(jd.height >> scale) - c->side) / 2;
        c->size = c->side < MUSE_MUSIC_COVER_PX ? c->side : MUSE_MUSIC_COVER_PX;
        if (c->side && c->side < 256 * 8 && jd_decomp(&jd, cover_out, (BYTE)scale) == JDR_OK) {
            finish_rows(c, c->size);
            size = c->size;
        }
    }
    heap_caps_free(c);
    return size;
}
