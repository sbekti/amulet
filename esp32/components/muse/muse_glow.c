#include "muse_glow.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "muse_mem.h"

#define SIZE 480
#define CORNER 70
#define DEPTH 40                              /* how far in the light reaches */
#define ACROSS 4                              /* pixels along the edge that share their light */
#define SIDE ((SIZE - 2 * CORNER) / ACROSS)   /* places on a straight side */
#define ARC 28                                /* and around a corner */
#define PLACES (4 * (SIDE + ARC))
#define NODES (PLACES / 2)                    /* every other place is worked out, the ones between are their mean */
#define ROWS 50                               /* the boxes: at the top and bottom, */
#define COLUMNS 48                            /* and beside them, with the rest of the corners' light */
#define EIGHTH (CORNER * (CORNER + 1) / 2)
#define BELL 153                              /* beyond it the light rounds to nothing, */
#define MARGIN 32                             /* which a ribbon's last pixels can reach */
#define REACHES 199                           /* eighths of a pixel, from 0 */

enum { WARM, WHITE, COOL, COLORS };
enum { RIBBONS = 2 };

/* A color as one number, with room between its parts for a sum. The panel takes 5 or 6 bits of each, so the rest is
 * spread over neighbors: SPREAD goes on top of it first. No part is above FULL, so that it fits. */
#define PACK(r, g, b) ((uint32_t)(r) | (uint32_t)(b) << 13 | (uint32_t)(g) << 22)
#define FULL 248
#define MORE(n) PACK(n, (n) / 2, n)
static const uint32_t SPREAD[4][4] = {
    { MORE(0), MORE(4), MORE(1), MORE(5) }, { MORE(6), MORE(2), MORE(7), MORE(3) },
    { MORE(1), MORE(5), MORE(0), MORE(4) }, { MORE(7), MORE(3), MORE(6), MORE(2) },
};

/* In the panel's byte order. */
static inline uint16_t panel(uint32_t c)
{
    return (uint16_t)((c & 0xF8) | (c >> 8 & 0x1F00) | c >> 27 | (c >> 11 & 0xE000));
}

static inline uint32_t mean(uint32_t a, uint32_t b)
{
    return (a + b) >> 1 & PACK(0xFF, 0xFF, 0xFF);
}

typedef struct {
    /* Made once, by muse_glow_start(). */
    uint8_t bell[BELL + MARGIN];   /* light by the distance from a ribbon's middle, 64 to a width */
    uint8_t tone[512];             /* the sum of the lights, by twos: too much of them turns white */
    uint8_t wave[256], swell[256]; /* a sine from 0 to 255, and one with narrow crests */
    uint16_t narrow[REACHES];      /* 2048 / a ribbon's width, by its reach */
    uint8_t arc[EIGHTH], in[EIGHTH];   /* a corner's pixel: its place, and how far in, in halves */
    /* Of this step. */
    uint8_t reach[RIBBONS][NODES], bright[RIBBONS][NODES];
    uint32_t corner[ARC][DEPTH];
    uint8_t corner_lit[ARC];       /* how many of them aren't dark */
    int8_t corner_of;              /* whose light `corner` has, -1 for none */
    bool over;
    uint32_t ms;
    int32_t level, power;          /* 16.16: the voice, smoothed; the fade in */
} glow_t;

static glow_t *g;

/* What each color of a ribbon is made of, where it runs and how deep, in 256ths. */
static const struct { int16_t r, g, b, ahead, deep; } LIGHT[COLORS] = {
    [WARM] = { 270, 84, 8, NODES - 6, 205 },
    [WHITE] = { 150, 190, 165, 0, 256 },
    [COOL] = { 10, 66, 330, 6, 312 },
};
static const struct { uint8_t r, g, b; } RIM[DEPTH] = { { 60, 64, 92 }, { 60, 64, 92 } };   /* the steady line */

__attribute__((cold)) bool muse_glow_start(void)
{
    if (g) {
        return true;
    }
    g = heap_caps_malloc(sizeof(*g), MUSE_BIG_CAPS);
    if (!g) {
        return false;
    }
    memset(g, 0, sizeof(*g));
    for (int i = 0; i < 256; i++) {
        float up = 0.5f + 0.5f * sinf(i * (float)M_PI / 128);
        g->wave[i] = (uint8_t)lroundf(255 * up);
        g->swell[i] = (uint8_t)lroundf(255 * powf(up, 1.6f));
    }
    for (int i = 0; i < REACHES; i++) {
        g->narrow[i] = (uint16_t)lroundf(2048 / (2.2f + 0.3f * i / 8));
    }
    for (int i = 0; i < BELL; i++) {
        g->bell[i] = (uint8_t)lroundf(255 * expf(-1.1f * i * i / 4096));
    }
    for (int i = 0; i < 512; i++) {
        g->tone[i] = (uint8_t)fminf(FULL, roundf(255 * (1 - expf(-i / 63.75f))));
    }
    for (int y = 0, i = 0; y < CORNER; y++) {
        for (int x = 0; x <= y; x++, i++) {   /* from the corner's center: y the farther */
            float in = CORNER - hypotf(x + 0.5f, y + 0.5f);
            g->in[i] = in < 0 || in >= DEPTH ? 2 * DEPTH : (uint8_t)(in < 0.5f ? 0 : lroundf(2 * in - 1));
            g->arc[i] = (uint8_t)(atan2f(x + 0.5f, y + 0.5f) * (ARC * 2 / (float)M_PI));
        }
    }
    return true;
}

void muse_glow_stop(void)
{
    free(g);
    g = NULL;
}

bool muse_glow_on(void)
{
    return g != NULL;
}

/* A step of `ms` toward `to`, at `rate` a second. */
static int32_t toward(int32_t from, int32_t to, uint32_t ms, int rate)
{
    int32_t part = (int32_t)(ms * rate);
    return from + (int32_t)((int64_t)(to - from) * (part > 1000 ? 1000 : part) / 1000);
}

/* What moves a ribbon: crests around the edge, 65536ths of a turn a second, and where it starts. */
enum { REACH_1A, REACH_1B, REACH_2A, REACH_2B, BRIGHT_1, BRIGHT_2, WAVES };
static const struct { int8_t crests; int16_t speed; uint16_t from; } WAVE[WAVES] = {
    [REACH_1A] = { 2, -15646, 0 }, [REACH_1B] = { 3, 9387, 10430 },
    [REACH_2A] = { 3, 12517, 25034 }, [REACH_2B] = { 1, -8344, 0 },
    [BRIGHT_1] = { 1, -11474, 6258 }, [BRIGHT_2] = { 2, 13560, 37551 },
};

__attribute__((optimize("Os"))) void muse_glow_step(uint32_t ms, int level, bool over)
{
    g->over = over;
    uint32_t passed = ms - g->ms;
    passed = passed > 1000 ? 1000 : passed;   /* also from a moving light to the still one, whose time is fixed */
    g->ms = ms;
    int32_t to = level << 16;
    g->level = toward(g->level, to, passed, to > g->level ? 16 : 6);
    g->power = toward(g->power, 255 << 16, passed, 7);
    int loud = 41 + (g->level >> 16) * 214 / 255;                       /* 0.16 to 1 */
    int far = loud * (REACHES - 1) / 255;                                         /* 24.8 pixels at most */
    int power = (g->power >> 16) * (140 + loud * 115 / 255) / 255;      /* 0.55 to 1 */
    uint16_t at[WAVES];
    for (int i = 0; i < WAVES; i++) {
        at[i] = (uint16_t)(WAVE[i].from + (int64_t)ms * WAVE[i].speed / 1000);
    }
    for (int p = 0; p < NODES; p++) {
        int one = 158 * g->swell[at[REACH_1A] >> 8] + 97 * g->wave[at[REACH_1B] >> 8];
        int two = 153 * g->swell[at[REACH_2A] >> 8] + 102 * g->wave[at[REACH_2B] >> 8];
        g->reach[0][p] = (uint8_t)((one >> 8) * far >> 8);
        g->reach[1][p] = (uint8_t)((two >> 8) * far >> 8);
        g->bright[0][p] = (uint8_t)((56 + (199 * g->wave[at[BRIGHT_1] >> 8] >> 8)) * power >> 8);
        g->bright[1][p] = (uint8_t)((31 + (153 * g->swell[at[BRIGHT_2] >> 8] >> 8)) * power >> 8);
        for (int i = 0; i < WAVES; i++) {
            at[i] += WAVE[i].crests * 65536 / NODES;
        }
    }
    g->corner_of = -1;
}

static inline uint32_t toned(int sum)
{
    sum >>= 9;
    return g->tone[sum > 511 ? 511 : sum];
}

/* The light at a node, from the edge inward. How many pixels of it aren't dark. */
static __attribute__((noinline)) int light(int node, uint32_t out[DEPTH])
{
    uint16_t sum[COLORS][DEPTH] = { 0 };
    int lit = 2;
    for (int c = 0; c < COLORS; c++) {
        int n = node + LIGHT[c].ahead;
        n = n >= NODES ? n - NODES : n;
        for (int r = 0; r < RIBBONS; r++) {
            int reach = g->reach[r][n], bright = g->bright[r][n], narrow = g->narrow[reach];
            int middle = (20 + reach) * LIGHT[c].deep >> 8, half = (BELL << 8) / narrow;
            int d = middle > half ? (middle - half) / 8 : 0, to = (middle + half) / 8 + 1, turn = (middle + 3) / 8;
            to = to > DEPTH ? DEPTH : to;
            turn = turn > to ? to : turn;
            int off = (middle - 4 - d * 8) * narrow;   /* from the middle, in 256ths */
            for (; d < turn; d++, off -= 8 * narrow) {
                sum[c][d] += g->bell[off >> 8] * bright >> 8;
            }
            for (off = (d * 8 + 4 - middle) * narrow; d < to; d++, off += 8 * narrow) {
                sum[c][d] += g->bell[off >> 8] * bright >> 8;
            }
            lit = to > lit ? to : lit;
        }
    }
    for (int d = 0; d < lit; d++) {
        int warm = sum[WARM][d], white = sum[WHITE][d], cool = sum[COOL][d];
#define SUM(k) toned(warm * LIGHT[WARM].k + white * LIGHT[WHITE].k + cool * LIGHT[COOL].k + (RIM[d].k << 8))
        uint32_t r = SUM(r), green = SUM(g), b = SUM(b);
#undef SUM
        int fade = (DEPTH - d) * 28;
        if (fade < 256) {
            r = r * fade >> 8, green = green * fade >> 8, b = b * fade >> 8;
        }
        out[d] = PACK(r, green, b);
    }
    memset(&out[lit], 0, (DEPTH - lit) * sizeof(out[0]));
    return lit;
}

/* The last two nodes, for the places between them. */
typedef struct {
    int node[2], lit[2];
    uint32_t light[2][DEPTH];
} nodes_t;

/* A place's light, and how much of it isn't dark. */
static __attribute__((noinline)) int beam(nodes_t *last, int place, uint32_t out[DEPTH])
{
    int at[2] = { place / 2, (place + 1) / 2 % NODES }, slot[2];
    for (int i = 0; i < 2; i++) {
        slot[i] = at[i] % 2;   /* neighbors never share one */
        if (last->node[slot[i]] != at[i]) {
            last->node[slot[i]] = at[i];
            last->lit[slot[i]] = light(at[i], last->light[slot[i]]);
        }
    }
    const uint32_t *a = last->light[slot[0]], *b = last->light[slot[1]];
    int lit = last->lit[slot[0]] > last->lit[slot[1]] ? last->lit[slot[0]] : last->lit[slot[1]];
    for (int d = 0; d < lit; d++) {
        out[d] = mean(a[d], b[d]);
    }
    return lit;
}

static inline int most(int a, int b, int c)
{
    a = a > b ? a : b;
    return a > c ? a : c;
}

/* A pixel that isn't black, with the light on it. */
static __attribute__((noinline)) uint16_t on_picture(uint16_t under, uint32_t light, uint32_t more)
{
    uint16_t color = __builtin_bswap16(under);
    int r = light & 0xFF, green = light >> 22, b = light >> 13 & 0xFF;
    int ur = (color >> 11) * 8, ug = (color >> 5 & 63) * 4, ub = (color & 31) * 8;
    if (g->over) {
        int room = 256 - most(r, green, b);
        r += ur * room >> 8, green += ug * room >> 8, b += ub * room >> 8;
    } else {
        int room = 256 - 3 * most(ur, ug, ub);
        if (room <= 0) {
            return under;
        }
        r = ur + (r * room >> 8), green = ug + (green * room >> 8), b = ub + (b * room >> 8);
    }
    return panel(PACK(r > FULL ? FULL : r, green > FULL ? FULL : green, b > FULL ? FULL : b) + more);
}

static inline void put(uint16_t *at, uint32_t light, uint32_t more)
{
    *at = *at ? on_picture(*at, light, more) : panel(light + more);
}

typedef struct {
    uint8_t *pixels;
    int stride, x0, y0, x1, y1;   /* the part of the screen that it holds, its ends exclusive */
    nodes_t last;
} canvas_t;

static inline uint16_t *pixel(const canvas_t *c, int x, int y)
{
    return (uint16_t *)(void *)(c->pixels + (y - c->y0) * c->stride) + (x - c->x0);
}

/* The straight sides, clockwise from the top. */
static __attribute__((noinline)) void paint_side(canvas_t *c, int side)
{
    bool level = side % 2 == 0, far = side == 1 || side == 2;   /* along x; on the right or at the bottom */
    int from = level ? c->x0 : c->y0, to = level ? c->x1 : c->y1;
    int low = level ? c->y0 : c->x0, high = level ? c->y1 : c->x1;
    from = from < CORNER ? CORNER : from;
    to = to > SIZE - CORNER ? SIZE - CORNER : to;
    int in0 = far ? SIZE - high : low, in1 = far ? SIZE - low : high;   /* how far in the canvas goes */
    in0 = in0 < 0 ? 0 : in0;
    in1 = in1 > DEPTH ? DEPTH : in1;
    if (in0 >= in1) {
        return;
    }
    uint32_t color[DEPTH];
    for (int along = from; along < to;) {
        int k = (along - CORNER) / ACROSS, end = CORNER + (k + 1) * ACROSS;
        end = end > to ? to : end;
        int lit = beam(&c->last, side * (SIDE + ARC) + (side < 2 ? k : SIDE - 1 - k), color);
        lit = lit > in1 ? in1 : lit;
        if (level) {
            for (int d = in0; d < lit; d++) {
                int y = far ? SIZE - 1 - d : d;
                uint16_t *at = pixel(c, 0, y);
                for (int x = along; x < end; x++) {
                    put(&at[x], color[d], SPREAD[y & 3][x & 3]);
                }
            }
        } else {
            for (int y = along; y < end; y++) {
                uint16_t *at = pixel(c, 0, y);
                for (int d = in0; d < lit; d++) {
                    int x = far ? SIZE - 1 - d : d;
                    put(&at[x], color[d], SPREAD[y & 3][x & 3]);
                }
            }
        }
        along = end;
    }
}

/* The corners, clockwise from the top right. */
static __attribute__((noinline)) void paint_corner(canvas_t *c, int corner)
{
    bool right = corner < 2, bottom = corner == 1 || corner == 2;
    int left = right ? SIZE - CORNER : 0, top = bottom ? SIZE - CORNER : 0;
    int x0 = c->x0 > left ? c->x0 : left, x1 = c->x1 < left + CORNER ? c->x1 : left + CORNER;
    int y0 = c->y0 > top ? c->y0 : top, y1 = c->y1 < top + CORNER ? c->y1 : top + CORNER;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (g->corner_of != corner) {
        memset(g->corner, 0, sizeof(g->corner));
        for (int i = 0; i < ARC; i++) {
            g->corner_lit[i] = (uint8_t)beam(&c->last, corner * (SIDE + ARC) + SIDE + i, g->corner[i]);
        }
        g->corner_of = (int8_t)corner;
    }
    for (int y = y0; y < y1; y++) {
        int v = bottom ? y - top : CORNER - 1 - y;
        uint16_t *row = pixel(c, 0, y);
        for (int x = x0; x < x1; x++) {
            int u = right ? x - left : CORNER - 1 - x;
            bool steep = u <= v;   /* nearer to the vertical through the corner's center */
            int i = steep ? v * (v + 1) / 2 + u : u * (u + 1) / 2 + v, in = g->in[i];
            int arc = steep ? g->arc[i] : ARC - 1 - g->arc[i];
            arc = right != bottom ? arc : ARC - 1 - arc;
            if (in / 2 >= g->corner_lit[arc]) {
                continue;
            }
            const uint32_t *a = &g->corner[arc][in / 2], *b = in & 1 && in < 2 * DEPTH - 1 ? a + 1 : a;
            put(&row[x], mean(*a, *b), SPREAD[y & 3][x & 3]);
        }
    }
}

void muse_glow_box(int i, int *x0, int *y0, int *x1, int *y1)
{
    bool level = i % 2 == 0;
    *x0 = i == 1 ? SIZE - COLUMNS : 0;
    *x1 = i == 3 ? COLUMNS : SIZE;
    *y0 = level ? (i ? SIZE - ROWS : 0) : ROWS;
    *y1 = level ? (i ? SIZE : ROWS) : SIZE - ROWS;
}

void muse_glow_paint(uint8_t *pixels, int stride, int x, int y, int w, int rows)
{
    canvas_t c = { pixels, stride, x, y, x + w, y + rows, .last.node = { -1, -1 } };
    for (int i = 0; g && i < 4; i++) {
        paint_side(&c, i);
        paint_corner(&c, i);
    }
}
