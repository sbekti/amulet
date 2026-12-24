#include "ogg_opus.h"

#include <string.h>

/* A page (RFC 3533, 6): "OggS", a version, flags, its last sample's number, a stream, a sequence number and a checksum, then a
 * table of lengths. A packet's lengths go on while they are 255. */
enum { FLAGS = 5, GRANULE = 6, LACES = 26, TABLE = 27, CONTINUED = 1, LAST = 4 };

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
