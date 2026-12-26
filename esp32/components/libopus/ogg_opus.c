#include "ogg_opus.h"

#include <string.h>

/* A page (RFC 3533, 6): "OggS", a version, flags, its last sample's number, a stream, a sequence number and a checksum, then a
 * table of lengths. A packet's lengths go on while they are 255. */
enum { FLAGS = 5, GRANULE = 6, STREAM = 14, NUMBER = 18, SUM = 22, LACES = 26, TABLE = 27, CONTINUED = 1, FIRST = 2, LAST = 4 };

static uint32_t little_endian(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

/* Goes to the page at `at`. False if there is none, or it goes on with a packet of the one before. */
static bool turn(ogg_opus_t *o, size_t at)
{
    const uint8_t *p = o->data + at;
    if (o->len - at < TABLE || memcmp(p, "OggS", 5) || (p[FLAGS] & CONTINUED)) return false;
    size_t body = at + TABLE + p[LACES], end = body;
    if (body > o->len) return false;
    for (unsigned i = 0; i < p[LACES]; i++) end += p[TABLE + i];
    if (end > o->len) return false;
    o->page = at;
    o->next_page = end;
    o->at = body;
    o->lace = 0;
    return true;
}

size_t ogg_opus_next(ogg_opus_t *o, const uint8_t **packet)
{
    while (o->lace == o->data[o->page + LACES]) {
        if (!turn(o, o->next_page)) return 0;
    }
    const uint8_t *laces = o->data + o->page + LACES;   /* their number, then each */
    size_t len = 0;
    uint8_t lace;
    do {
        if (o->lace == laces[0]) return 0;
        lace = laces[++o->lace];
        len += lace;
    } while (lace == 255);
    *packet = o->data + o->at;
    o->at += len;
    return len;
}

bool ogg_opus_open(ogg_opus_t *o, const void *data, size_t len)
{
    const uint8_t *head, *tags;
    *o = (ogg_opus_t){ .data = data, .len = len };
    if (!turn(o, 0)) return false;
    /* "OpusHead", a version, the channels, the samples to skip. */
    if (ogg_opus_next(o, &head) < 19 || memcmp(head, "OpusHead", 8) || head[9] != 1) return false;
    if (ogg_opus_next(o, &tags) < 8 || memcmp(tags, "OpusTags", 8)) return false;
    o->skip = head[10] | head[11] << 8;
    ogg_opus_t last = *o;
    while (turn(&last, last.next_page)) { }
    if (!(last.data[last.page + FLAGS] & LAST)) return false;
    uint32_t end = little_endian(last.data + last.page + GRANULE);   /* 24 hours fit */
    o->samples = end > o->skip ? end - o->skip : 0;
    return true;
}

bool ogg_opus_open_page(ogg_opus_t *o, const void *page, size_t len)
{
    *o = (ogg_opus_t){ .data = page, .len = len };
    return turn(o, 0);
}

/* ---- Writing ---- */

#define SKIP 120               /* the encoder's 2.5 ms, at 48 kHz */
#define PACKET_SAMPLES 960     /* 20 ms */

static void put(uint8_t *out, uint64_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) out[i] = (uint8_t)(value >> 8 * i);
}

/* The page's head, around a body that is in place. laces: how many lengths, each `lace`. */
static size_t finish(uint8_t *page, int flags, uint64_t samples, uint32_t stream, uint32_t number, unsigned laces, uint8_t lace)
{
    size_t len = TABLE + laces + laces * lace;
    memcpy(page, "OggS", 5);
    page[FLAGS] = (uint8_t)flags;
    put(page + GRANULE, samples, 8);
    put(page + STREAM, stream, 4);
    put(page + NUMBER, number, 4);
    put(page + SUM, 0, 4);
    page[LACES] = (uint8_t)laces;
    memset(page + TABLE, lace, laces);
    uint32_t sum = 0;   /* CRC-32, polynomial 0x04c11db7, from the highest bit */
    for (size_t i = 0; i < len; i++) {
        sum ^= (uint32_t)page[i] << 24;
        for (int bit = 0; bit < 8; bit++) sum = sum << 1 ^ (sum >> 31 ? 0x04c11db7 : 0);
    }
    put(page + SUM, sum, 4);
    return len;
}

size_t ogg_opus_write_head(uint8_t *out, uint32_t stream)
{
    uint8_t *head = out + TABLE + 1;
    memcpy(head, "OpusHead\1\1", 10);   /* its version, one channel */
    put(head + 10, SKIP, 2);
    put(head + 12, 16000, 4);            /* the rate it was recorded at */
    put(head + 16, 0, 3);                /* no gain, one stream */
    size_t len = finish(out, FIRST, 0, stream, 0, 1, 19);
    uint8_t *tags = out + len + TABLE + 1;
    memset(tags, 0, 25);
    memcpy(tags, "OpusTags", 8);
    put(tags + 8, 9, 4);
    memcpy(tags + 12, "muse_opus", 9);   /* what wrote it, then no comments */
    return len + finish(out + len, 0, 0, stream, 1, 1, 25);
}

void ogg_opus_write_page(uint8_t *page, uint32_t stream, uint32_t number, uint32_t end, unsigned packets, uint8_t bytes, bool last)
{
    finish(page, last ? LAST : 0, (uint64_t)end * PACKET_SAMPLES, stream, number + 2, packets, bytes);
}
