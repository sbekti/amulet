/* The ROM's compressor, as muse_png.c calls it, over this computer's zlib. */
#pragma once

#include <assert.h>
#include <stdbool.h>
#include <zlib.h>

typedef int mz_bool;
typedef mz_bool (*tdefl_put_buf_func_ptr)(const void *data, int len, void *user);
typedef enum { TDEFL_STATUS_PUT_BUF_FAILED = -1, TDEFL_STATUS_OKAY = 0, TDEFL_STATUS_DONE = 1 } tdefl_status;
typedef enum { TDEFL_NO_FLUSH = 0, TDEFL_FINISH = 4 } tdefl_flush;
enum { TDEFL_WRITE_ZLIB_HEADER = 0x01000, TDEFL_GREEDY_PARSING_FLAG = 0x04000 };
typedef struct {
    z_stream z;
    tdefl_put_buf_func_ptr put;
    void *user;
    unsigned char out[1000];   /* small: several calls even for a small picture */
} tdefl_compressor;

static inline tdefl_status tdefl_init(tdefl_compressor *c, tdefl_put_buf_func_ptr put, void *user, int flags)
{
    assert(flags & TDEFL_WRITE_ZLIB_HEADER);
    c->z = (z_stream){ 0 };
    c->put = put;
    c->user = user;
    return deflateInit(&c->z, 1) == Z_OK ? TDEFL_STATUS_OKAY : TDEFL_STATUS_PUT_BUF_FAILED;
}

static inline tdefl_status tdefl_compress_buffer(tdefl_compressor *c, const void *data, size_t len, tdefl_flush flush)
{
    int result;
    c->z.next_in = (void *)data;
    c->z.avail_in = (unsigned)len;
    do {
        c->z.next_out = c->out;
        c->z.avail_out = sizeof(c->out);
        result = deflate(&c->z, flush == TDEFL_FINISH ? Z_FINISH : Z_NO_FLUSH);
        int made = (int)(sizeof(c->out) - c->z.avail_out);
        if (made && !c->put(c->out, made, c->user)) {
            deflateEnd(&c->z);
            return TDEFL_STATUS_PUT_BUF_FAILED;
        }
    } while (!c->z.avail_out);
    if (flush != TDEFL_FINISH) return TDEFL_STATUS_OKAY;
    deflateEnd(&c->z);
    return result == Z_STREAM_END ? TDEFL_STATUS_DONE : TDEFL_STATUS_PUT_BUF_FAILED;
}
