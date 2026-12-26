/* Runs functions of the owner's Bounce.app on the host: a Thumb-1
 * interpreter plus the few Symbian imports that the game world uses.
 * The original binary is read at run time and never enters git.
 * Addresses named fo_* and CALL() arguments are file offsets, as in the
 * comments of game.h. The code section starts at file offset 0x7c and is linked at
 * 0x10000000. Doubles are stored high word first (ARM FPA order). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { IMG = 0x10000000, IMG_SIZE = 0x20000, HEAP = 0x20000000, HEAP_SIZE = 0x800000,
       STACK = 0x30000000, STACK_SIZE = 0x40000, IMPORTS = 0x40000000, STOP = 0x50000000,
       IAT = 0x10016fcc, IAT_SLOTS = 474 };

static unsigned char original_img[IMG_SIZE], original_heap[HEAP_SIZE], original_stack[STACK_SIZE];
static uint32_t R[16], original_brk;
static int flag_n, flag_z, flag_c, flag_v;
static uint64_t original_steps;
static const unsigned char *stream_p;
static unsigned stream_left;
static int rsc_id, rsc_next;

static void original_fail(const char *why, uint32_t a)
{
    fprintf(stderr, "original: %s %x at fo %x (lr fo %x)\n", why, a, R[15] - IMG + 0x7c, R[14] - IMG + 0x7c);
    exit(2);
}

static unsigned char *mem(uint32_t a, unsigned n)
{
    if (a - IMG < IMG_SIZE - n) return original_img + (a - IMG);
    if (a - HEAP < HEAP_SIZE - n) return original_heap + (a - HEAP);
    if (a - STACK < STACK_SIZE - n) return original_stack + (a - STACK);
    original_fail("bad address", a);
    return 0;
}

static uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, mem(a, 4), 4); return v; }
static uint32_t r16(uint32_t a) { uint16_t v; memcpy(&v, mem(a, 2), 2); return v; }
static uint32_t r8(uint32_t a) { return *mem(a, 1); }
static void w32(uint32_t a, uint32_t v) { memcpy(mem(a, 4), &v, 4); }
static void w16(uint32_t a, uint32_t v) { uint16_t h = (uint16_t)v; memcpy(mem(a, 2), &h, 2); }
static void w8(uint32_t a, uint32_t v) { *mem(a, 1) = (unsigned char)v; }

static double join(uint32_t hi, uint32_t lo)
{
    uint64_t u = (uint64_t)hi << 32 | lo;
    double d;
    memcpy(&d, &u, 8);
    return d;
}
static double rdbl(uint32_t a) { return join(r32(a), r32(a + 4)); }
static void wdbl(uint32_t a, double d)
{
    uint64_t u;
    memcpy(&u, &d, 8);
    w32(a, (uint32_t)(u >> 32));
    w32(a + 4, (uint32_t)u);
}
static void ret_dbl(double d)
{
    uint64_t u;
    memcpy(&u, &d, 8);
    R[0] = (uint32_t)(u >> 32);
    R[1] = (uint32_t)u;
}

static uint32_t original_alloc(uint32_t n)
{
    uint32_t a = HEAP + original_brk;
    original_brk += (n + 7) & ~7u;
    if (original_brk > HEAP_SIZE - 0x1000) original_fail("heap full", n);
    memset(original_heap + (a - HEAP), 0, n);
    return a;
}

/* ---- imports ---- */

/* TTrap: a leave returns from Trap() a second time with the error. */
static struct { uint32_t regs[16], err; } traps[16];
static int trap_n;
static void leave(int32_t err)
{
    if (!trap_n) original_fail("untrapped leave", (uint32_t)err);
    trap_n--;
    memcpy(R, traps[trap_n].regs, sizeof R);
    w32(traps[trap_n].err, (uint32_t)err);
    R[0] = (uint32_t)err;
    R[14] = traps[trap_n].regs[14];
}

static int stream_bytes(void *to, unsigned n)
{
    if (stream_left < n) { leave(-25); return 0; }
    memcpy(to, stream_p, n);
    stream_p += n;
    stream_left -= n;
    return 1;
}

static void set_rect(uint32_t a, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    w32(a, (uint32_t)x1); w32(a + 4, (uint32_t)y1); w32(a + 8, (uint32_t)x2); w32(a + 12, (uint32_t)y2);
}

#define X1(a) ((int32_t)r32(a))
#define Y1(a) ((int32_t)r32((a) + 4))
#define X2(a) ((int32_t)r32((a) + 8))
#define Y2(a) ((int32_t)r32((a) + 12))

/* Ordinals from the import directory; names are the EUSER.DEF exports. */
static struct { char dll[12]; int ord; } iat[IAT_SLOTS];

/* Resources 18 to 21 of bounce.r01, which 0x2464 reads: how the small and the big ball move in the air, then in water. */
static const double resource_forces[4][10] = {
    {1.0, 0.0, 0.0, 1.0, 5.0, 0.06, 0.002664, 0.008, 0.6, 0.9},
    {1.0, 0.0, 0.0, 1.0, 8.0, 0.08, 0.002664, 0.008, 0.6, 0.9},
    {1.5649717514124293, 0.56497175141242939, 0.0, 1.0, 5.0, 0.048, 0.002664, 0.0, 1.0, 1.0},
    {1.5649717514124293, 0.56497175141242939, 0.0, -0.7344632768361582, 8.0, 0.04, 0.002664, 0.0, 1.0, 1.0},
};

static void import(int slot)
{
    const char *dll = iat[slot].dll;
    int ord = iat[slot].ord;
    double a = join(R[0], R[1]), b = join(R[2], R[3]);
    if (!strcmp(dll, "EUSER")) switch (ord) {
    case 1: memset(mem(R[0], R[2]), (int)R[1], R[2]); return;
    case 2: memmove(mem(R[0], R[2]), mem(R[1], R[2]), R[2]); return;
    case 3: case 35: R[0] = original_alloc(R[0]); return;       /* CBase::newL, User::AllocL */
    case 84: {                                                               /* RPointerArrayBase::Append */
        uint32_t n = r32(R[0]);
        if (!r32(R[0] + 4)) w32(R[0] + 4, original_alloc(64));
        w32(r32(R[0] + 4) + 4 * n, R[1]);
        w32(R[0], n + 1);
        R[0] = 0;
        return;
    }
    case 116: R[0] = r32(R[0] + 12) + r32(R[0] + 8) * R[1]; return;           /* CArrayFixBase::At */
    case 557: {                                                              /* CArrayFixBase::InsertL */
        uint32_t t = R[0], n = r32(t + 4), len = r32(t + 8), at = R[1];
        unsigned char *p = mem(r32(t + 12), 4);
        memmove(p + len * (at + 1), p + len * at, len * (n - at));
        memcpy(p + len * at, mem(R[2], len), len);
        w32(t + 4, n + 1);
        return;
    }
    case 158: { int32_t x = (X1(R[1]) + X2(R[1])) / 2, y = (Y1(R[1]) + Y2(R[1])) / 2;
        w32(R[0], (uint32_t)x); w32(R[0] + 4, (uint32_t)y); return; }        /* TRect::Center */
    case 225: { uint32_t r = R[0], p = R[1];                                   /* TRect::Contains */
        R[0] = X1(p) >= X1(r) && X1(p) < X2(r) && Y1(p) >= Y1(r) && Y1(p) < Y2(r); return; }
    case 530: R[0] = (uint32_t)(Y2(R[0]) - Y1(R[0])); return;
    case 1222: R[0] = (uint32_t)(X2(R[0]) - X1(R[0])); return;
    case 1086: { int32_t w = X2(R[1]) - X1(R[1]), h = Y2(R[1]) - Y1(R[1]);
        w32(R[0], (uint32_t)w); w32(R[0] + 4, (uint32_t)h); return; }
    case 576: { uint32_t p = R[0], q = R[1];                                   /* TRect::Intersects */
        R[0] = X1(p) < X2(p) && Y1(p) < Y2(p) && X1(q) < X2(q) && Y1(q) < Y2(q) &&
               X1(p) < X2(q) && X1(q) < X2(p) && Y1(p) < Y2(q) && Y1(q) < Y2(p); return; }
    case 574: { uint32_t p = R[0], q = R[1];                                   /* TRect::Intersection */
        int32_t l = X1(p) > X1(q) ? X1(p) : X1(q), t = Y1(p) > Y1(q) ? Y1(p) : Y1(q);
        int32_t r = X2(p) < X2(q) ? X2(p) : X2(q), m = Y2(p) < Y2(q) ? Y2(p) : Y2(q);
        if (l >= r || t >= m) l = t = r = m = 0;
        set_rect(p, l, t, r, m); return; }
    case 587: R[0] = X1(R[0]) >= X2(R[0]) || Y1(R[0]) >= Y2(R[0]); return;
    case 710: { int32_t x = X1(R[1]), y = Y1(R[1]);
        set_rect(R[0], X1(R[0]) + x, Y1(R[0]) + y, X2(R[0]) + x, Y2(R[0]) + y); return; }
    case 711: { int32_t x = (int32_t)R[1], y = (int32_t)R[2];
        set_rect(R[0], X1(R[0]) + x, Y1(R[0]) + y, X2(R[0]) + x, Y2(R[0]) + y); return; }
    case 987: w32(R[0] + 12, r32(R[0] + 4) + R[1]); return;                   /* TRect::SetHeight */
    case 1038: w32(R[0] + 8, r32(R[0]) + R[1]); return;                       /* TRect::SetWidth */
    case 1028: set_rect(R[0], X1(R[0]), Y1(R[0]), X1(R[0]) + X1(R[1]), Y1(R[0]) + Y1(R[1])); return;
    case 1369: set_rect(R[0], 0, 0, 0, 0); return;
    case 1370: set_rect(R[0], 0, 0, X1(R[1]), Y1(R[1])); return;
    case 1371: { int32_t x = X1(R[1]), y = Y1(R[1]); set_rect(R[0], x, y, x + X1(R[2]), y + Y1(R[2])); return; }
    case 1372: { int32_t x = X1(R[1]), y = Y1(R[1]); set_rect(R[0], x, y, X1(R[2]), Y1(R[2])); return; }
    case 1521: R[0] = X1(R[0]) == X1(R[1]) && Y1(R[0]) == Y1(R[1]); return;
    case 1576: R[0] = X1(R[0]) != X1(R[1]) || Y1(R[0]) != Y1(R[1]); return;
    case 1489: { int32_t x = X1(R[1]), y = Y1(R[1]);                          /* TPoint += */
        w32(R[0], r32(R[0]) + (uint32_t)x); w32(R[0] + 4, r32(R[0] + 4) + (uint32_t)y); return; }
    case 1558: { int32_t x = -X1(R[1]), y = -Y1(R[1]); w32(R[0], (uint32_t)x); w32(R[0] + 4, (uint32_t)y); return; }
    case 1560: case 1604: case 1591: { int s = ord == 1560 ? -1 : 1;
        int32_t x = X1(R[1]) + s * X1(R[2]), y = Y1(R[1]) + s * Y1(R[2]);
        w32(R[0], (uint32_t)x); w32(R[0] + 4, (uint32_t)y); return; }
    case 1148:                                                               /* TTrap::Trap */
        if (trap_n == 16) original_fail("traps nested", 0);
        memcpy(traps[trap_n].regs, R, sizeof R);
        traps[trap_n++].err = R[1];
        w32(R[1], 0);
        R[0] = 0;
        return;
    case 1164: if (trap_n) trap_n--; return;
    case 630: leave((int32_t)R[0]); return;
    case 627: if ((int32_t)R[0] < 0) leave((int32_t)R[0]); return;
    case 1082: wdbl(R[0], sin(rdbl(R[1]))); R[0] = 0; return;
    case 254: wdbl(R[0], cos(rdbl(R[1]))); R[0] = 0; return;
    case 1101: wdbl(R[0], sqrt(rdbl(R[1]))); R[0] = 0; return;
    case 1514: R[0] = (uint32_t)((int32_t)R[0] / (int32_t)R[1]); return;
    case 1569: R[0] = (uint32_t)((int32_t)R[0] % (int32_t)R[1]); return;
    case 1528: ret_dbl((double)(int32_t)R[0]); return;
    case 1283: case 1282: case 1431: case 251: case 250: case 828: case 829: case 858: case 859: case 933:
    case 1359: case 1504: case 1506: case 174: case 1347: case 824: case 825: return; /* no game state */
    default: break;
    }
    if (!strcmp(dll, "EUSER")) switch (ord) {
    case 1454: ret_dbl(a + b); return;
    case 1613: ret_dbl(a - b); return;
    case 1570: ret_dbl(a * b); return;
    case 1512: ret_dbl(a / b); return;
    case 1579: ret_dbl(-a); return;
    case 1526: R[0] = (uint32_t)(int32_t)a; return;
    case 1534: case 1578: case 1541: case 1523: case 1531: R[0] = (uint32_t)((a > b) - (a < b)); return;
    case 1373: set_rect(R[0], (int32_t)R[1], (int32_t)R[2], (int32_t)R[3], (int32_t)r32(R[13])); return;
    case 857: return;
    case 1255: return;
    case 939: w32(R[0] + 4, 0); return;                                       /* CArrayFixBase::Reset */
    case 1324: w32(R[0] + 4, 0); w32(R[0] + 8, R[2]); w32(R[0] + 12, original_alloc(R[2] * 1400)); return; /* CArrayFixBase */
    case 945: for (uint32_t k = r32(R[0] + 4); k < R[1]; k++)                  /* CArrayFixBase::ResizeL */
            memcpy(mem(r32(R[0] + 12) + k * r32(R[0] + 8), r32(R[0] + 8)), mem(R[2], r32(R[0] + 8)), r32(R[0] + 8));
        w32(R[0] + 4, R[1]); return;
    default: break;
    }
    if (!strcmp(dll, "ESTOR")) switch (ord) {
    case 350: { signed char v = 0; if (stream_bytes(&v, 1)) R[0] = (uint32_t)v; return; }
    case 348: { int16_t v = 0; if (stream_bytes(&v, 2)) R[0] = (uint32_t)v; return; }
    case 349: { int32_t v = 0; if (stream_bytes(&v, 4)) R[0] = (uint32_t)v; return; }
    case 360: case 357: { unsigned n = R[2] * (ord == 360 ? 2 : 1); unsigned char skip[512];
        if (n > sizeof skip) original_fail("long string", n);
        stream_bytes(skip, n); return; }
    case 355: { unsigned char skip[4]; stream_bytes(skip, 4); return; }
    default: break;
    }
    /* Resource readers serve the four ball transforms (resources 18 to 21). */
    if (!strcmp(dll, "CONE") && ord == 38) { rsc_id = (int)(R[2] & 0xff); rsc_next = 0; return; }
    if (!strcmp(dll, "BAFL") && ord == 106) { ret_dbl(resource_forces[rsc_id - 18][rsc_next++]); return; }
    if (!strcmp(dll, "CONE") || !strcmp(dll, "GDI") || !strcmp(dll, "WS32") || !strcmp(dll, "FBSCLI")) { R[0] = 0; return; }
    fprintf(stderr, "import %s %d\n", dll, ord);
    original_fail("unknown import", (uint32_t)slot);
}

/* Internal functions replaced by host code: file offset to handler. */
typedef void (*hook_t)(void);
static hook_t hooks[IMG_SIZE / 2];
static void hook(uint32_t fo, hook_t f) { hooks[(fo - 0x7c) >> 1] = f; }

/* ---- Thumb-1 interpreter ---- */

static uint32_t set_nz(uint32_t v) { flag_n = v >> 31; flag_z = !v; return v; }
static uint32_t adc(uint32_t a, uint32_t b, int c)
{
    uint64_t u = (uint64_t)a + b + (unsigned)c;
    uint32_t v = (uint32_t)u;
    flag_c = (int)(u >> 32);
    flag_v = (int)((~(a ^ b) & (a ^ v)) >> 31);
    return set_nz(v);
}
static uint32_t sub(uint32_t a, uint32_t b) { return adc(a, ~b, 1); }
static uint32_t shift(int op, uint32_t v, uint32_t n)
{
    if (!n) return set_nz(v);
    if (op == 0) { flag_c = n > 32 ? 0 : (int)(v >> (32 - n) & 1); v = n > 31 ? 0 : v << n; }
    else if (op == 1) { flag_c = n > 32 ? 0 : (int)(v >> (n - 1) & 1); v = n > 31 ? 0 : v >> n; }
    else { if (n > 31) { flag_c = (int)(v >> 31); v = (uint32_t)((int32_t)v >> 31); }
           else { flag_c = (int)(v >> (n - 1) & 1); v = (uint32_t)((int32_t)v >> n); } }
    return set_nz(v);
}
static int condition(int c)
{
    int t;
    switch (c >> 1) {
    case 0: t = flag_z; break;
    case 1: t = flag_c; break;
    case 2: t = flag_n; break;
    case 3: t = flag_v; break;
    case 4: t = flag_c && !flag_z; break;
    case 5: t = flag_n == flag_v; break;
    default: t = !flag_z && flag_n == flag_v; break;
    }
    return c & 1 ? !t : t;
}

static void step(void)
{
    uint32_t pc = R[15], i = r16(pc), next = pc + 2;
    int d = i & 7, s = i >> 3 & 7, n = i >> 6 & 7, hi = i >> 8 & 7;
    original_steps++;
    R[15] = pc + 4;  /* what an instruction reads */
    switch (i >> 12) {
    case 0: case 1:
        if ((i >> 11 & 3) < 3) {
            int op = i >> 11 & 3, k = i >> 6 & 31;
            if (op && !k) k = 32;
            R[d] = shift(op, R[s], (uint32_t)k);
        } else {
            uint32_t v = i & 0x400 ? (uint32_t)n : R[n];
            R[d] = i & 0x200 ? sub(R[s], v) : adc(R[s], v, 0);
        }
        break;
    case 2: case 3: {
        uint32_t k = i & 255;
        switch (i >> 11 & 3) {
        case 0: R[hi] = set_nz(k); break;
        case 1: sub(R[hi], k); break;
        case 2: R[hi] = adc(R[hi], k, 0); break;
        default: R[hi] = sub(R[hi], k); break;
        }
        break;
    }
    case 4:
        if (i & 0x800) { R[hi] = r32((R[15] & ~3u) + (i & 255) * 4); break; }
        if (i & 0x400) {
            int dd = d | (i >> 4 & 8), ss = i >> 3 & 15;
            uint32_t v = R[ss];
            switch (i >> 8 & 3) {
            case 0: R[dd] += v; if (dd == 15) next = R[15] & ~1u; break;
            case 1: sub(R[dd], v); break;
            case 2: R[dd] = v; if (dd == 15) next = v & ~1u; break;
            default: next = v & ~1u; break;
            }
            break;
        }
        switch (i >> 6 & 15) {
        case 0: R[d] = set_nz(R[d] & R[s]); break;
        case 1: R[d] = set_nz(R[d] ^ R[s]); break;
        case 2: R[d] = shift(0, R[d], R[s] & 255); break;
        case 3: R[d] = shift(1, R[d], R[s] & 255); break;
        case 4: R[d] = shift(2, R[d], R[s] & 255); break;
        case 5: R[d] = adc(R[d], R[s], flag_c); break;
        case 6: R[d] = adc(R[d], ~R[s], flag_c); break;
        case 8: set_nz(R[d] & R[s]); break;
        case 9: R[d] = sub(0, R[s]); break;
        case 10: sub(R[d], R[s]); break;
        case 11: adc(R[d], R[s], 0); break;
        case 12: R[d] = set_nz(R[d] | R[s]); break;
        case 13: R[d] = set_nz(R[d] * R[s]); break;
        case 14: R[d] = set_nz(R[d] & ~R[s]); break;
        case 15: R[d] = set_nz(~R[s]); break;
        default: original_fail("instruction", i);
        }
        break;
    case 5: {
        uint32_t a = R[s] + R[n];
        switch (i >> 9 & 7) {
        case 0: w32(a, R[d]); break;
        case 1: w16(a, R[d]); break;
        case 2: w8(a, R[d]); break;
        case 3: R[d] = (uint32_t)(int32_t)(int8_t)r8(a); break;
        case 4: R[d] = r32(a); break;
        case 5: R[d] = r16(a); break;
        case 6: R[d] = r8(a); break;
        default: R[d] = (uint32_t)(int32_t)(int16_t)r16(a); break;
        }
        break;
    }
    case 6: { uint32_t a = R[s] + (i >> 6 & 31) * 4; if (i & 0x800) R[d] = r32(a); else w32(a, R[d]); break; }
    case 7: { uint32_t a = R[s] + (i >> 6 & 31); if (i & 0x800) R[d] = r8(a); else w8(a, R[d]); break; }
    case 8: { uint32_t a = R[s] + (i >> 6 & 31) * 2; if (i & 0x800) R[d] = r16(a); else w16(a, R[d]); break; }
    case 9: { uint32_t a = R[13] + (i & 255) * 4; if (i & 0x800) R[hi] = r32(a); else w32(a, R[hi]); break; }
    case 10: R[hi] = (i & 0x800 ? R[13] : R[15] & ~3u) + (i & 255) * 4; break;
    case 11:
        if ((i & 0xff00) == 0xb000) { R[13] += (i & 0x80 ? -(i & 127) : i & 127) * 4; break; }
        if ((i & 0xfe00) == 0xb400) {
            if (i & 0x100) w32(R[13] -= 4, R[14]);
            for (int k = 7; k >= 0; k--) if (i >> k & 1) w32(R[13] -= 4, R[k]);
        } else if ((i & 0xfe00) == 0xbc00) {
            for (int k = 0; k < 8; k++) if (i >> k & 1) { R[k] = r32(R[13]); R[13] += 4; }
            if (i & 0x100) { next = r32(R[13]) & ~1u; R[13] += 4; }
        } else original_fail("instruction", i);
        break;
    case 12: {
        uint32_t a = R[hi];
        for (int k = 0; k < 8; k++) if (i >> k & 1) { if (i & 0x800) R[k] = r32(a); else w32(a, R[k]); a += 4; }
        if (!(i & 0x800) || !(i >> hi & 1)) R[hi] = a;
        break;
    }
    case 13:
        if ((i >> 8 & 15) >= 14) original_fail("instruction", i);
        if (condition(i >> 8 & 15)) next = R[15] + (uint32_t)((int32_t)(int8_t)i * 2);
        break;
    case 14:
        if (i & 0x800) original_fail("instruction", i);
        next = R[15] + (uint32_t)((int32_t)(i << 21) >> 20);
        break;
    default:
        if (i & 0x800) original_fail("instruction", i);
        {
            uint32_t low = r16(pc + 2);
            next = R[15] + (uint32_t)((int32_t)(i << 21) >> 9) + (low & 0x7ff) * 2;
            R[14] = (pc + 4) | 1;
        }
        break;
    }
    R[15] = next;
}

static uint32_t original_run(uint32_t pc)
{
    R[14] = STOP | 1;
    R[15] = pc & ~1u;
    uint64_t limit = original_steps + 200000000u;
    while (R[15] != STOP) {
        if (R[15] >= IMPORTS && R[15] < IMPORTS + IAT_SLOTS * 4) {
            uint32_t slot = (R[15] - IMPORTS) / 4;
            import((int)slot);
            R[15] = R[14] & ~1u;
        } else if (R[15] - IMG < IMG_SIZE && hooks[(R[15] - IMG) >> 1]) {
            hooks[(R[15] - IMG) >> 1]();
            R[15] = R[14] & ~1u;
        } else step();
        if (original_steps > limit) original_fail("endless loop", R[15]);
    }
    return R[0];
}

/* Calls the original function at a file offset; up to eight arguments. */
#define CALL(fo, ...) original_call(fo, (const uint32_t[8]){__VA_ARGS__})
static uint32_t original_call(uint32_t fo, const uint32_t *arg)
{
    R[13] = STACK + STACK_SIZE - 0x100;
    for (int k = 0; k < 4; k++) R[k] = arg[k];
    for (uint32_t k = 4; k < 8; k++) w32(R[13] + (k - 4) * 4, arg[k]);
    return original_run(IMG + fo - 0x7c);
}

static int original_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static unsigned char file[IMG_SIZE];
    size_t n = fread(file, 1, sizeof file, f);
    fclose(f);
    if (n < 0x18198 || memcmp(file + 16, "EPOC", 4)) return 0;
    memcpy(original_img, file + 0x7c, n - 0x7c);
    /* Import directory: per DLL a name offset, a count and the ordinals. */
    uint32_t base = 0x177b8, p = base + 4, slot = 0;
    while (slot < IAT_SLOTS) {
        uint32_t name, count;
        memcpy(&name, file + p, 4); memcpy(&count, file + p + 4, 4);
        p += 8;
        for (uint32_t k = 0; k < count && slot < IAT_SLOTS; k++, p += 4, slot++) {
            sscanf((const char *)file + base + name, "%11[A-Z0-9a-z]", iat[slot].dll);
            memcpy(&iat[slot].ord, file + p, 4);
            w32(IAT + slot * 4, (IMPORTS + slot * 4) | 1);
        }
    }
    return 1;
}
