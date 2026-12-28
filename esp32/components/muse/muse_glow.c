#include "muse_glow.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "muse_mem.h"

#define SIZE 480
#define CORNER 70
#define DEPTH 40                              /* how far in the light reaches */
#define ACROSS 4                              /* pixels along the edge that share their light: a place */
#define SIDE ((SIZE - 2 * CORNER) / ACROSS)   /* places on a straight side */
#define ARC 28                                /* and around a corner */
#define PLACES (4 * (SIDE + ARC))             /* clockwise from the top's left end */
#define NODES (PLACES / 4)                    /* every fourth place is worked out, the others from these */
#define EIGHTH (CORNER * (CORNER + 1) / 2)

/* The edge in windows: the corners, clockwise from the top right, then each side in four parts. */
#define PART 21                               /* places of a part. A side's last has one more */
#define WINDOWS (4 + 4 * 4)

#define BELL 153                              /* beyond it the light rounds to nothing, */
#define MARGIN 60                             /* which a ribbon's last sample can reach */
#define REACHES 199                           /* eighths of a pixel, from 0 */

#define TALK 20                               /* the node at the Talk button, which is on the top edge of an upright screen */
#define PAST 64                               /* the voice of the last half second, 8 ms each */

#define TILE 8
#define TILES (SIZE / TILE)
#define ENDS 9                                /* rows of tiles at the top, and at the bottom, that are kept whole */
#define BESIDE (DEPTH / TILE)                 /* tiles kept at each side between them */
#define KEPT (2 * ENDS * TILES + (TILES - 2 * ENDS) * 2 * BESIDE)
#define TILE_BYTES (TILE * TILE * 2)
#define CHUNK 32                              /* tiles whose memory is taken together */
#define CHUNKS 8                              /* for Home. With a song on it, it doesn't fit */

enum { WARM, WHITE, COOL, COLORS };
enum { RIBBONS = 2 };

typedef struct {
    /* Made once, by muse_glow_start(). */
    uint8_t bell[BELL + MARGIN];   /* light by the distance from a ribbon's middle, 64 to a width */
    uint8_t tone[512];             /* the sum of the lights, by twos: too much of them turns white */
    uint8_t wave[256], crest[256]; /* a sine from 0 to 255, and one with narrow crests */
    uint16_t narrow[REACHES];      /* 2048 / a ribbon's width, by its reach */
    uint8_t wide[CORNER];          /* how many pixels of a corner's row show, from its center's column */
    uint16_t spot[EIGHTH];         /* a corner's pixel: its place * 128 + how far in, in halves */
    /* Of this step. */
    uint8_t reach[RIBBONS][NODES], bright[RIBBONS][NODES];
    uint8_t past[PAST], now;       /* the voice, smoothed */
    bool over;
    uint8_t talk;                  /* the node at the Talk button */
    uint32_t ms, flow;             /* the time; how far the ribbons have run */
    int32_t level, power;          /* 16.16: the voice, smoothed; the fade in */
    /* The light of the window at hand, or of all the edge alike (plain). A place's from the edge inward, each as two pixels
     * for the panel: the second is a little brighter, for every other one of the screen (DITHER). */
    int8_t window;                 /* -1: none */
    uint8_t lit[ARC], plain_lit;   /* how many of a place's pixels aren't dark */
    uint32_t beams[ARC][DEPTH], plain[DEPTH];
    bool odd;                      /* every other step, both are a little brighter */
    /* What is under it: a tile's number from 1, or 0 for a black one. */
    uint8_t *chunk[CHUNKS];
    uint16_t used, free;           /* tiles ever taken; the first one given back, which holds the next */
    atomic_bool full;              /* there was no room for one */
    atomic_bool gone;              /* another picture is on the panel */
    uint16_t tile[KEPT];
} glow_t;

static glow_t *g;

/* A color as one number: 10 bits for each part, which take a sum of four. No part is above FULL, so that DITHER fits on
 * top of the sum. */
#define PACK(r, g, b) ((uint32_t)(r) | (uint32_t)(b) << 10 | (uint32_t)(g) << 20)
#define FULL 248
/* The panel takes 5 or 6 bits of each part. The rest is spread over neighbors and over two steps, in quarters. */
#define DITHER(quarters) PACK(8 * (quarters), 4 * (quarters), 8 * (quarters))

/* A sum of four colors for the panel, in its byte order. */
static inline uint32_t panel(uint32_t c)
{
    return (c >> 2 & 0xF8) | (c >> 7 & 0x1F00) | (c >> 27 & 7) | (c >> 11 & 0xE000);
}

static inline uint32_t pixels(uint32_t c)
{
    return panel(c) | panel(c + DITHER(2)) << 16;
}

static inline uint32_t mean(uint32_t a, uint32_t b)
{
    return (a + b) >> 1 & PACK(0xFF, 0xFF, 0xFF);
}

/* What each color of a ribbon is made of, how many nodes ahead it runs, and how deep, in 256ths. */
static const struct { int16_t r, g, b, ahead, deep; } LIGHT[COLORS] = {
    [WARM] = { 270, 84, 8, NODES - 3, 205 },
    [WHITE] = { 150, 190, 165, 0, 256 },
    [COOL] = { 10, 66, 330, 3, 312 },
};

/* What moves a ribbon: crests around the edge, 65536ths of a turn a second, and where it starts. */
enum { REACH_1A, REACH_1B, REACH_2A, REACH_2B, BRIGHT_1, BRIGHT_2, WAVES };
static const struct { int8_t crests; int16_t speed; uint16_t from; } WAVE[WAVES] = {
    [REACH_1A] = { 2, -15646, 0 }, [REACH_1B] = { 3, 9387, 10430 },
    [REACH_2A] = { 3, 12517, 25034 }, [REACH_2B] = { 1, -8344, 0 },
    [BRIGHT_1] = { 1, -11474, 6258 }, [BRIGHT_2] = { 2, 13560, 37551 },
};

__attribute__((cold)) bool muse_glow_start(uint32_t ms, int quarter_turns)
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
        g->crest[i] = (uint8_t)lroundf(255 * up * up);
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
            int half = in < 0 || in >= DEPTH ? 2 * DEPTH : in < 0.5f ? 0 : (int)lroundf(2 * in - 1);
            g->spot[i] = (uint16_t)((int)(atan2f(x + 0.5f, y + 0.5f) * (ARC * 2 / (float)M_PI)) * 128 + half);
        }
    }
    for (int y = 0; y < CORNER; y++) {
        g->wide[y] = (uint8_t)lroundf(sqrtf(CORNER * CORNER - (y + 0.5f) * (y + 0.5f)));
    }
    g->window = -1;
    g->ms = ms;
    g->talk = (uint8_t)((TALK + quarter_turns * NODES / 4) % NODES);
    return true;
}

void muse_glow_stop(void)
{
    for (int i = 0; g && i < CHUNKS; i++) {
        free(g->chunk[i]);
    }
    free(g);
    g = NULL;
}

bool muse_glow_on(void)
{
    return g != NULL;
}

/* ---- The light ---- */

/* A step of `ms` toward `to`, at `rate` a second. */
static int32_t toward(int32_t from, int32_t to, uint32_t ms, int rate)
{
    int32_t part = (int32_t)(ms * rate);
    return from + (int32_t)((int64_t)(to - from) * (part > 1000 ? 1000 : part) / 1000);
}

static inline uint32_t toned(int sum)
{
    sum >>= 9;
    return g->tone[sum > 511 ? 511 : sum];
}

/* The light at a node, from the edge inward: worked out for pairs of pixels, with their neighbors' in it. How many pixels
 * of it aren't dark. */
static __attribute__((noinline)) int light(int node, uint32_t out[DEPTH])
{
    uint16_t sum[COLORS][DEPTH / 2] = { 0 };
    int lit = 1;
    for (int c = 0; c < COLORS; c++) {
        int n = node + LIGHT[c].ahead;
        n = n >= NODES ? n - NODES : n;
        for (int r = 0; r < RIBBONS; r++) {
            int reach = g->reach[r][n], bright = g->bright[r][n], narrow = g->narrow[reach];
            int middle = (20 + reach) * LIGHT[c].deep >> 8, half = (BELL << 8) / narrow;
            int slow = c == WARM;   /* toward the edge it fades half as fast, and so reaches it */
            int d = middle > half << slow ? (middle - (half << slow)) / 16 : 0, to = (middle + half) / 16 + 1, turn = (middle + 7) / 16;
            to = to > DEPTH / 2 ? DEPTH / 2 : to;
            turn = turn > to ? to : turn;
            int off = (middle - 8 - d * 16) * narrow >> slow;   /* from the middle, in 256ths */
            for (; d < turn; d++, off -= 16 * narrow >> slow) {
                sum[c][d] += g->bell[off >> 8] * bright >> 8;
            }
            for (off = (d * 16 + 8 - middle) * narrow; d < to; d++, off += 16 * narrow) {
                sum[c][d] += g->bell[off >> 8] * bright >> 8;
            }
            lit = to > lit ? to : lit;
        }
    }
    uint32_t before = 0;
    for (int d = 0; d < lit; d++) {
        int warm = sum[WARM][d], white = sum[WHITE][d], cool = sum[COOL][d];
        uint32_t red = toned(warm * LIGHT[WARM].r + white * LIGHT[WHITE].r + cool * LIGHT[COOL].r);
        uint32_t green = toned(warm * LIGHT[WARM].g + white * LIGHT[WHITE].g + cool * LIGHT[COOL].g);
        uint32_t blue = toned(warm * LIGHT[WARM].b + white * LIGHT[WHITE].b + cool * LIGHT[COOL].b);
        int fade = (DEPTH - 2 * d) * 28;
        if (fade < 256) {
            red = red * fade >> 8, green = green * fade >> 8, blue = blue * fade >> 8;
        }
        uint32_t color = PACK(red, green, blue);
        out[2 * d] = d > 1 ? mean(color, mean(color, before)) : color;
        if (d > 1) {
            out[2 * d - 1] = mean(before, mean(before, color));
        }
        out[2 * d + 1] = color;
        before = color;
    }
    memset(&out[2 * lit], 0, (DEPTH - 2 * lit) * sizeof(out[0]));
    return 2 * lit;
}

/* The ribbons where they are now. */
static void spread(void)
{
    uint16_t at[WAVES];
    for (int i = 0; i < WAVES; i++) {
        at[i] = (uint16_t)(WAVE[i].from + (int64_t)g->flow * WAVE[i].speed / 1000);
    }
    int power = g->power >> 16;
    for (int n = 0; n < NODES; n++) {
        int away = abs(n - g->talk);
        away = away > NODES / 2 ? NODES - away : away;
        int voice = g->past[(g->now - away) & (PAST - 1)];   /* 8 ms from node to node */
        int far = 32 + (voice * 167 >> 8), strong = (150 + (voice * 105 >> 8)) * power >> 8;
        int one = 158 * g->crest[at[REACH_1A] >> 8] + 97 * g->wave[at[REACH_1B] >> 8];
        int two = 153 * g->crest[at[REACH_2A] >> 8] + 102 * g->wave[at[REACH_2B] >> 8];
        g->reach[0][n] = (uint8_t)((one >> 8) * far >> 8);
        g->reach[1][n] = (uint8_t)((two >> 8) * far >> 8);
        g->bright[0][n] = (uint8_t)((56 + (199 * g->wave[at[BRIGHT_1] >> 8] >> 8)) * strong >> 8);
        g->bright[1][n] = (uint8_t)((31 + (153 * g->crest[at[BRIGHT_2] >> 8] >> 8)) * strong >> 8);
        for (int i = 0; i < WAVES; i++) {
            at[i] += WAVE[i].crests * 65536 / NODES;
        }
    }
    g->window = -1;
    g->plain_lit = (uint8_t)light(g->talk, g->plain);
    for (int d = 0; d < g->plain_lit; d++) {
        g->plain[d] = pixels(4 * g->plain[d]);
    }
}

void muse_glow_step(uint32_t ms, int level, bool over)
{
    uint32_t passed = ms - g->ms, slots = ms / 8 - g->ms / 8;
    g->ms = ms;
    g->over = over;
    int32_t to = level << 16, was = g->level;
    g->odd = !g->odd;
    g->level = toward(was, to, passed, to > was ? 14 : 9);
    g->power = toward(g->power, 255 << 16, passed, 7);
    slots = slots > PAST ? PAST : slots;
    for (uint32_t i = 1; i <= slots; i++) {
        g->now = (g->now + 1) & (PAST - 1);
        g->past[g->now] = (uint8_t)((was + (int64_t)(g->level - was) * i / slots) >> 16);
    }
    g->flow += passed + (passed * (g->level >> 16) >> 8);   /* twice as fast for a loud one */
    spread();
}

void muse_glow_still(bool over)
{
    g->over = over;
    g->flow = 4200;   /* all of the edge is lit then */
    g->power = 255 << 16;
    memset(g->past, 80, sizeof(g->past));
    spread();
}

/* ---- Where it goes ---- */

typedef struct {
    int x0, y0, x1, y1;   /* the ends exclusive */
} rect_t;

static rect_t both(rect_t a, rect_t b)
{
    return (rect_t){ a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1 };
}

static bool none(rect_t r)
{
    return r.x0 >= r.x1 || r.y0 >= r.y1;
}

static int parts_places(int part)
{
    return part == 3 ? PART + 1 : PART;
}

static rect_t window(int i)
{
    if (i < 4) {
        int x = i < 2 ? SIZE - CORNER : 0, y = i == 1 || i == 2 ? SIZE - CORNER : 0;
        return (rect_t){ x, y, x + CORNER, y + CORNER };
    }
    int side = (i - 4) / 4, part = (i - 4) % 4, from = CORNER + part * PART * ACROSS, to = from + parts_places(part) * ACROSS;
    int near = side == 1 || side == 2 ? SIZE - DEPTH : 0;
    return side % 2 ? (rect_t){ near, from, near + DEPTH, to } : (rect_t){ from, near, to, near + DEPTH };
}

/* The light of window i's places, along x or down, or around a corner. */
static void prepare(int i)
{
    if (g->window == i) {
        return;
    }
    g->window = (int8_t)i;
    int side = (i - 4) / 4, part = (i - 4) % 4, count = i < 4 ? ARC : parts_places(part);
    int place = i < 4 ? i * (SIDE + ARC) + SIDE : side * (SIDE + ARC) + (side < 2 ? part * PART : SIDE - part * PART - count);
    uint32_t node[2][DEPTH], dither = g->odd ? DITHER(1) : 0;
    int lit[2], a = 0;   /* node[a] is the light at the last node, the other one at the next */
    lit[1] = light(place / 4, node[1]);
    /* Along x or down from the first of them on. The left side's and the bottom's go the other way. */
    int k = i < 4 || side < 2 ? 0 : count - 1, step = k ? -1 : 1;
    for (int left = count; left > 0;) {
        a ^= 1;
        lit[a ^ 1] = light((place / 4 + 1) % NODES, node[a ^ 1]);
        int quarter = place % 4, places = 4 - quarter < left ? 4 - quarter : left, most = lit[0] > lit[1] ? lit[0] : lit[1];
        for (int d = 0; d < most; d++) {
            uint32_t from = node[a][d], more = node[a ^ 1][d] - from, color = 4 * from + quarter * more + dither;
            uint32_t *beam = &g->beams[k][d];
            for (int j = 0; j < places; j++, color += more, beam += step * DEPTH) {
                *beam = pixels(color);
            }
        }
        for (int j = 0; j < places; j++, k += step) {
            g->lit[k] = (uint8_t)most;
            if (i < 4) {
                memset(&g->beams[k][most], 0, (DEPTH - most) * sizeof(uint32_t));   /* a corner looks there too */
            }
        }
        place += places;
        left -= places;
    }
}

void muse_glow_box(int i, int *x0, int *y0, int *x1, int *y1)
{
    bool level = i % 2 == 0;
    *x0 = i == 1 ? SIZE - DEPTH : 0;
    *x1 = i == 3 ? DEPTH : SIZE;
    *y0 = level ? (i ? SIZE - CORNER : 0) : CORNER;
    *y1 = level ? (i ? SIZE : CORNER) : SIZE - CORNER;
}

/* ---- Painting ---- */

static inline int most(int a, int b, int c)
{
    a = a > b ? a : b;
    return a > c ? a : c;
}

/* A pixel that isn't black, with the light on it. */
static __attribute__((noinline)) uint16_t on_picture(uint16_t under, uint16_t light)
{
    uint16_t a = __builtin_bswap16(under), b = __builtin_bswap16(light);
    int r = (a >> 11) * 8, green = (a >> 5 & 63) * 4, blue = (a & 31) * 8;
    int lr = (b >> 11) * 8, lg = (b >> 5 & 63) * 4, lb = (b & 31) * 8;
    if (g->over) {
        int room = 256 - most(lr, lg, lb);
        r = lr + (r * room >> 8), green = lg + (green * room >> 8), blue = lb + (blue * room >> 8);
    } else {
        int room = 256 - 3 * most(r, green, blue);
        if (room <= 0) {
            return under;
        }
        r += lr * room >> 8, green += lg * room >> 8, blue += lb * room >> 8;
    }
    r = r > 255 ? 255 : r, green = green > 255 ? 255 : green, blue = blue > 255 ? 255 : blue;
    return __builtin_bswap16((uint16_t)(r >> 3 << 11 | green >> 2 << 5 | blue >> 3));
}

/* The first or second of two pixels, by its place on the screen. */
static inline void put(uint16_t *at, uint32_t two, int which)
{
    uint16_t light = (uint16_t)(two >> (which & 1) * 16);
    *at = *at ? on_picture(*at, light) : light;
}

typedef struct {
    uint8_t *pixels;
    int stride;
    rect_t holds;
    const uint32_t *beams;   /* a place's, or everywhere the same */
    const uint8_t *lit;
    int step;                /* to the next place's: 1, or 0 */
} canvas_t;

static inline uint16_t *row_of(const canvas_t *c, int y)
{
    return (uint16_t *)(void *)(c->pixels + (y - c->holds.y0) * c->stride) - c->holds.x0;
}

/* A part of the top or the bottom. */
static __attribute__((noinline)) void paint_level(const canvas_t *c, int i, rect_t r)
{
    int from = CORNER + (i - 4) % 4 * PART * ACROSS;
    for (int y = r.y0; y < r.y1; y++) {
        uint16_t *at = row_of(c, y);
        int d = y < DEPTH ? y : SIZE - 1 - y;
        const uint32_t *beam = &c->beams[(r.x0 - from) / ACROSS * c->step * DEPTH + d];
        const uint8_t *lit = &c->lit[(r.x0 - from) / ACROSS * c->step];
        for (int x = r.x0, end; x < r.x1; x = end, beam += c->step * DEPTH, lit += c->step) {
            end = x + ACROSS - (x - from) % ACROSS;
            end = end > r.x1 ? r.x1 : end;
            if (d >= *lit) {
                continue;
            }
            uint32_t two = *beam, *pair = (uint32_t *)(void *)&at[x];
            if (end - x == ACROSS && !(pair[0] | pair[1])) {   /* nearly all of them */
                pair[0] = pair[1] = y & 1 ? two >> 16 | two << 16 : two;
            } else {
                for (; x < end; x++) {
                    put(&at[x], two, x + y);
                }
            }
        }
    }
}

/* A part of a side. */
static __attribute__((noinline)) void paint_upright(const canvas_t *c, int i, rect_t r)
{
    int from = CORNER + (i - 4) % 4 * PART * ACROSS;
    bool right = r.x0 >= SIZE - DEPTH;
    int d0 = right ? SIZE - r.x1 : r.x0, d1 = right ? SIZE - r.x0 : r.x1, step = right ? -1 : 1;
    for (int y = r.y0; y < r.y1; y++) {
        int k = (y - from) / ACROSS * c->step, end = d1 < c->lit[k] ? d1 : c->lit[k], first = right ? SIZE - 1 - d0 : d0;
        uint16_t *to = &row_of(c, y)[first];
        const uint16_t *beam = (const uint16_t *)(const void *)&c->beams[k * DEPTH + d0];
        for (int d = d0, odd = (first + y) & 1; d < end; d++, to += step, beam += 2, odd ^= 1) {
            *to = *to ? on_picture(*to, beam[odd]) : beam[odd];
        }
    }
}

static __attribute__((noinline)) void paint_corner(const canvas_t *c, int i, rect_t r)
{
    bool right = i < 2, bottom = i == 1 || i == 2;
    int deepest = 0;
    for (int k = 0; k < ARC; k++) {
        deepest = c->lit[k * c->step] > deepest ? c->lit[k * c->step] : deepest;
    }
    /* A place's beam: by its angle from the vertical through the corner's center, or from the horizontal. */
    const uint32_t *beam[2][ARC];
    for (int k = 0; k < ARC; k++) {
        beam[right != bottom][k] = &c->beams[k * c->step * DEPTH];
        beam[right == bottom][k] = &c->beams[(ARC - 1 - k) * c->step * DEPTH];
    }
    int low = right ? r.x0 - (SIZE - CORNER) : CORNER - r.x1, step = right ? -1 : 1;
    int high = right ? r.x1 - (SIZE - CORNER) : CORNER - r.x0;
    for (int y = r.y0; y < r.y1; y++) {
        int v = bottom ? y - (SIZE - CORNER) : CORNER - 1 - y, u = (g->wide[v] < high ? g->wide[v] : high) - 1;
        int x = right ? SIZE - CORNER + u : CORNER - 1 - u;
        uint16_t *to = &row_of(c, y)[x];
        const uint16_t *spot = &g->spot[u * (u + 1) / 2 + v];
        const uint32_t *const *beams = beam[0];
        for (int odd = (x + y) & 1; u >= low; u--, to += step, odd ^= 1) {   /* from the outside in */
            if (u <= v && beams == beam[0]) {   /* nearer to the vertical from here on */
                beams = beam[1];
                spot = &g->spot[v * (v + 1) / 2 + u];
            }
            int d = ((*spot & 127) + odd) >> 1;   /* a half goes to one side and the other in turn */
            if (d > deepest) {
                break;
            }
            if (d < DEPTH) {
                uint16_t light = ((const uint16_t *)(const void *)&beams[*spot >> 7][d])[odd];
                if (light) {
                    *to = *to ? on_picture(*to, light) : light;
                }
            }
            spot -= u > v ? u : 1;
        }
    }
}

static void paint_window(const canvas_t *c, int i, rect_t r)
{
    (i < 4 ? paint_corner : (i - 4) / 4 % 2 ? paint_upright : paint_level)(c, i, r);
}

static void paint(const canvas_t *c, bool plain)
{
    for (int i = 0; i < WINDOWS; i++) {
        rect_t r = both(window(i), c->holds);
        if (none(r)) {
            continue;
        }
        if (!plain) {
            prepare(i);
        }
        paint_window(c, i, r);
    }
}

void muse_glow_paint(uint8_t *pixels, int stride, int x, int y, int w, int rows)
{
    if (g) {
        paint(&(canvas_t){ pixels, stride, { x, y, x + w, y + rows }, g->beams[0], g->lit, 1 }, false);
    }
}

/* ---- What is under it ---- */

static uint16_t *tile(int number)
{
    return (uint16_t *)(void *)(g->chunk[(number - 1) / CHUNK] + (number - 1) % CHUNK * TILE_BYTES);
}

/* Where the number of the tile in column x, row y is. */
static uint16_t *number_of(int x, int y)
{
    if (y < ENDS) {
        return &g->tile[y * TILES + x];
    }
    if (y >= TILES - ENDS) {
        return &g->tile[KEPT - (TILES - y) * TILES + x];
    }
    return &g->tile[ENDS * TILES + (y - ENDS) * 2 * BESIDE + (x < BESIDE ? x : x - (TILES - 2 * BESIDE))];
}

/* A black tile's number, 0 if there is no more room. */
static int new_tile(void)
{
    int number = g->free;
    if (number) {
        g->free = *tile(number);
    } else {
        int chunk = g->used / CHUNK;
        if (chunk == CHUNKS || (!g->chunk[chunk] && !(g->chunk[chunk] = heap_caps_malloc(CHUNK * TILE_BYTES, MUSE_BIG_CAPS)))) {
            return 0;
        }
        number = ++g->used;
    }
    memset(tile(number), 0, TILE_BYTES);
    return number;
}

void muse_glow_forget(void)
{
    if (g) {
        memset(g->tile, 0, sizeof(g->tile));
        g->used = g->free = 0;
        g->full = g->gone = false;
    }
}

bool muse_glow_covered(void)
{
    return g && g->gone;
}

bool muse_glow_kept(void)
{
    return g && !g->full && !g->gone;
}

static bool dark(const uint16_t *pixels, int count)
{
    int any = 0;
    for (int i = 0; i < count; i++) {
        any |= pixels[i];
    }
    return !any;
}

/* The part `r` of a tile, whose pixels start at `pixels`. */
static void keep_tile(int tx, int ty, rect_t r, const uint8_t *pixels, int stride)
{
    uint16_t *number = number_of(tx, ty);
    int w = r.x1 - r.x0;
    bool black = true;
    for (int y = r.y0; black && y < r.y1; y++) {
        black = dark((const uint16_t *)(const void *)(pixels + (y - r.y0) * stride), w);
    }
    if (black && !*number) {
        return;
    }
    if (!*number && !(*number = (uint16_t)new_tile())) {
        g->full = true;
        return;
    }
    uint16_t *to = tile(*number);
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(&to[y % TILE * TILE + r.x0 % TILE], pixels + (y - r.y0) * stride, w * 2);
    }
    if (black && dark(to, TILE * TILE)) {
        *to = g->free;
        g->free = *number;
        *number = 0;
    }
}

void muse_glow_keep(const uint8_t *pixels, int stride, int x, int y, int w, int rows)
{
    if (!muse_glow_kept()) {
        return;
    }
    rect_t holds = { x, y, x + w, y + rows };
    for (int ty = y / TILE; ty * TILE < holds.y1; ty++) {
        bool ends = ty < ENDS || ty >= TILES - ENDS;
        for (int tx = x / TILE; tx * TILE < holds.x1; tx++) {
            if (!ends && tx >= BESIDE && tx < TILES - BESIDE) {
                tx = TILES - BESIDE - 1;
                continue;
            }
            rect_t r = both((rect_t){ tx * TILE, ty * TILE, (tx + 1) * TILE, (ty + 1) * TILE }, holds);
            bool middle = r.x0 >= CORNER && r.x1 <= SIZE - CORNER && r.y0 >= DEPTH && r.y1 <= SIZE - DEPTH;
            if (!none(r) && !middle) {
                keep_tile(tx, ty, r, pixels + (r.y0 - y) * stride + (r.x0 - x) * 2, stride);
            }
        }
    }
}

/* ---- To the panel ---- */

static void put_under(uint8_t *dst, int stride, rect_t w)
{
    memset(dst, 0, (w.y1 - w.y0) * stride);
    for (int ty = w.y0 / TILE; ty * TILE < w.y1; ty++) {
        for (int tx = w.x0 / TILE; tx * TILE < w.x1; tx++) {
            int number = *number_of(tx, ty);
            if (!number) {
                continue;
            }
            rect_t r = both((rect_t){ tx * TILE, ty * TILE, (tx + 1) * TILE, (ty + 1) * TILE }, w);
            for (int y = r.y0; y < r.y1; y++) {
                memcpy(dst + (y - w.y0) * stride + (r.x0 - w.x0) * 2, &tile(number)[y % TILE * TILE + r.x0 % TILE], (r.x1 - r.x0) * 2);
            }
        }
    }
}

muse_board_win_t muse_glow_render(uint8_t *dst, int part)
{
    if (!muse_glow_kept()) {
        return (muse_board_win_t){ 0 };
    }
    int i = part < 8 ? part / 2 : part - 4;   /* a corner comes in two halves */
    prepare(i);
    rect_t w = window(i);
    if (part < 8) {
        int half = w.y0 + 36;
        *(part % 2 ? &w.y0 : &w.y1) = half;
    }
    int stride = (w.x1 - w.x0) * 2;
    put_under(dst, stride, w);
    paint_window(&(canvas_t){ dst, stride, w, g->beams[0], g->lit, 1 }, i, w);
    return (muse_board_win_t){ w.x0, w.y0, w.x1 - w.x0, w.y1 - w.y0 };
}

void muse_glow_paint_plain(uint8_t *pixels, int stride, int x, int y, int w, int rows)
{
    if (g) {
        g->gone = true;
        paint(&(canvas_t){ pixels, stride, { x, y, x + w, y + rows }, g->plain, &g->plain_lit, 0 }, true);
    }
}
