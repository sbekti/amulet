/* The packets of an .opus file in memory (RFC 7845), for mg_opus_decode(): one mono stream, each packet within a page. Such a
 * file with packets mg_opus.h takes: ffmpeg -i IN -ac 1 -ar 16000 -c:a libopus -application lowdelay OUT.opus */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t page, next_page;     /* where this page and the one after it start */
    size_t at;                  /* the next packet */
    unsigned lace;              /* its first length in the page's table */
    uint32_t skip;              /* samples at 48 kHz to drop at the start */
    uint32_t samples;           /* and to play after them */
} ogg_opus_t;

/* False if it's no such file, or not all of it. `data` stays the caller's, for as long as the packets are used. */
bool ogg_opus_open(ogg_opus_t *o, const void *data, size_t len);

/* One page of such a file, for its packets alone: a file played a page at a time. */
bool ogg_opus_open_page(ogg_opus_t *o, const void *page, size_t len);

/* The next packet's length, and where it is. 0 at the end, or where the file is damaged. */
size_t ogg_opus_next(ogg_opus_t *o, const uint8_t **packet);

/* Writing one: a head, then pages of up to 50 packets of 20 ms, all of the same length. The time of a page is then its place in the file,
 * and a file that was cut off plays to its last whole page. */
#define OGG_OPUS_PAGE_PACKETS 50
#define OGG_OPUS_PAGE_BYTES(packets, bytes) (27 + (packets) * (1 + (bytes)))   /* bytes under 255 */
#define OGG_OPUS_HEAD_BYTES 100   /* and 16 pages are a multiple of 4: a card takes them without copies */

/* Returns OGG_OPUS_HEAD_BYTES. stream: any number, the same for the whole file. */
size_t ogg_opus_write_head(uint8_t *out, uint32_t stream);
/* The page around its packets, which are in place already, from OGG_OPUS_PAGE_BYTES(packets, 0) on. number: from 0. end: the packets
 * in the file with this page's. */
void ogg_opus_write_page(uint8_t *page, uint32_t stream, uint32_t number, uint32_t end, unsigned packets, uint8_t bytes, bool last);

#ifdef __cplusplus
}
#endif
