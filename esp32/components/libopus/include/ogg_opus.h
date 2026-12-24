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

/* The next packet's length, and where it is. 0 at the end, or where the file is damaged. */
size_t ogg_opus_next(ogg_opus_t *o, const uint8_t **packet);

#ifdef __cplusplus
}
#endif
