#include "muse_music_tag.h"

#include <string.h>

#include "muse_text.h"

UINT muse_music_part_read(FIL *file, muse_music_part_t *part, void *out, UINT n)
{
    UINT done = 0;
    if (n > part->left) n = (UINT)part->left;
    if (!out && !part->unsync) {
        part->at += n;
        part->left -= n;
        return n;
    }
    if (f_tell(file) != part->at && f_lseek(file, part->at) != FR_OK) return 0;
    while (done < n && part->left) {
        uint8_t skipped[64], *to = out ? (uint8_t *)out + done : skipped;
        UINT want = out || n - done < sizeof(skipped) ? n - done : sizeof(skipped), got, kept = 0;
        if (want > part->left) want = (UINT)part->left;
        if (f_read(file, to, want, &got) != FR_OK || !got) break;
        part->at += got;
        for (UINT i = 0; i < got; i++) {
            bool stuffed = part->unsync && part->was_ff && !to[i];
            part->was_ff = to[i] == 0xff;
            if (!stuffed) to[kept++] = to[i];
        }
        part->left -= part->all_count ? got : kept;
        done += kept;
    }
    return done;
}

static uint32_t big_endian(const uint8_t *b, int n)
{
    uint32_t v = 0;
    while (n--) v = v << 8 | *b++;
    return v;
}

/* Seven bits a byte, so that no size looks like sound. */
static uint32_t syncsafe(const uint8_t *b)
{
    return (b[0] & 0x7fu) << 21 | (b[1] & 0x7fu) << 14 | (b[2] & 0x7fu) << 7 | (b[3] & 0x7fu);
}

static size_t put_utf8(char *out, size_t len, size_t cap, uint32_t c)
{
    if (c < 0x80 && len + 1 < cap) {
        out[len++] = (char)c;
    } else if (c >= 0x80 && c < 0x800 && len + 2 < cap) {
        out[len++] = (char)(0xc0 | c >> 6);
        out[len++] = (char)(0x80 | (c & 0x3f));
    } else if (c >= 0x800 && c < 0x10000 && len + 3 < cap) {
        out[len++] = (char)(0xe0 | c >> 12);
        out[len++] = (char)(0x80 | (c >> 6 & 0x3f));
        out[len++] = (char)(0x80 | (c & 0x3f));
    }
    return len;
}

enum { LATIN1, UTF16, UTF16_BE, UTF8 };

/* A tag's text, up to its first 0, in letters the screen's fonts have. Others go, as do the stray bytes some tags end in. */
static void text(char *out, size_t cap, int encoding, const uint8_t *b, UINT n)
{
    size_t len = 0;
    bool little = encoding == UTF16 && n >= 2 && b[0] == 0xff;
    UINT step = encoding == UTF16 || encoding == UTF16_BE ? 2 : 1;
    if (encoding == UTF16 && n >= 2 && (b[0] == 0xff || b[0] == 0xfe)) b += 2, n -= 2;   /* its byte order */
    for (; n >= step; b += step, n -= step) {
        uint32_t c = step == 1 ? b[0] : little ? b[0] | (uint32_t)b[1] << 8 : (uint32_t)b[0] << 8 | b[1];
        if (!c) break;
        if (encoding == UTF8 && len + 1 < cap) out[len++] = (char)c;
        else if (encoding != UTF8 && (c < 0xd800 || c > 0xdfff)) len = put_utf8(out, len, cap, c);
    }
    out[len] = 0;
    muse_text_to_ascii(out, cap);
    len = 0;
    for (const char *at = out; *at; at++) {
        if (*at > 0 && *at < 0x7f) out[len++] = *at < ' ' ? ' ' : *at;   /* a line's end would end the text for the app */
    }
    while (len && out[len - 1] == ' ') len--;   /* ID3v1 pads with them */
    out[len] = 0;
}

/* A picture's frame, up to its file: an encoding, a format or MIME type, a kind, and a description. */
static void picture(FIL *file, muse_music_part_t frame, bool v22, muse_music_tag_t *tag)
{
    enum { FRONT_COVER = 3 };
    uint8_t b[2], kind;
    if (!muse_music_part_read(file, &frame, b, 1)) return;
    bool wide = b[0] == UTF16 || b[0] == UTF16_BE;
    if (v22) {
        (void)muse_music_part_read(file, &frame, NULL, 3);
    } else {
        for (uint8_t c = 1; c && muse_music_part_read(file, &frame, &c, 1);) {}
    }
    if (!muse_music_part_read(file, &frame, &kind, 1)) return;
    UINT n = wide ? 2 : 1;
    do {
        if (muse_music_part_read(file, &frame, b, n) < n) return;
    } while (b[0] || (wide && b[1]));
    if (!tag->cover.left || kind == FRONT_COVER) tag->cover = frame;
}

void muse_music_tag(FIL *file, muse_music_tag_t *tag)
{
    uint8_t h[128];
    *tag = (muse_music_tag_t){ 0 };
    muse_music_part_t rest = { .left = 10 };
    if (muse_music_part_read(file, &rest, h, 10) == 10 && !memcmp(h, "ID3", 3)) {
        int version = h[3];
        rest.left = syncsafe(h + 6);
        rest.unsync = h[5] & 0x80 && version < 4;   /* 2.4 marks its frames instead */
        tag->sound = rest.at + rest.left + (h[5] & 0x10 ? 10 : 0);   /* a footer */
        if (h[5] & 0x40 && version > 2 && muse_music_part_read(file, &rest, h, 4) == 4) {   /* an extended header */
            (void)muse_music_part_read(file, &rest, NULL, version > 3 ? syncsafe(h) - 4 : big_endian(h, 4));
        }
        const UINT head = version == 2 ? 6 : 10, id = version == 2 ? 3 : 4;
        while (version >= 2 && version <= 4 && muse_music_part_read(file, &rest, h, head) == head && h[0]) {
            muse_music_part_t frame = rest;
            uint32_t size = version == 2 ? big_endian(h + 3, 3) : version == 3 ? big_endian(h + 4, 4) : syncsafe(h + 4);
            if (size > rest.left) break;
            frame.left = size;
            if (version == 4) {
                frame.unsync = frame.all_count = h[9] & 0x02;
                if (h[9] & 0x01) (void)muse_music_part_read(file, &frame, NULL, 4);   /* its length */
            }
            bool coded = version == 3 ? h[9] & 0xc0 : version == 4 && h[9] & 0x0c;   /* packed or encrypted */
            bool title = !memcmp(h, version == 2 ? "TT2" : "TIT2", id), artist = !memcmp(h, version == 2 ? "TP1" : "TPE1", id);
            if (!coded && (title || artist)) {
                uint8_t t[sizeof(h)];
                UINT got = muse_music_part_read(file, &frame, t, sizeof(t));
                if (got > 1) text(title ? tag->title : tag->artist, sizeof(tag->title), t[0], t + 1, got - 1);
            } else if (!coded && !memcmp(h, version == 2 ? "PIC" : "APIC", id)) {
                picture(file, frame, version == 2, tag);
            }
            (void)muse_music_part_read(file, &rest, NULL, size);
        }
    }
    if (!tag->title[0] && f_size(file) > sizeof(h)) {
        muse_music_part_t end = { .at = f_size(file) - sizeof(h), .left = sizeof(h) };
        if (muse_music_part_read(file, &end, h, sizeof(h)) == sizeof(h) && !memcmp(h, "TAG", 3)) {
            text(tag->title, sizeof(tag->title), LATIN1, h + 3, 30);
            text(tag->artist, sizeof(tag->artist), LATIN1, h + 33, 30);
        }
    }
}
