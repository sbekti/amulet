/* Writes a recording as the charm does (mg_opus.c, ogg_opus.c) and reads it back, for test_clip.py: harness SOUND.raw OUT.opus.
 * SOUND.raw is 16 kHz mono. Prints how many packets the whole file has, and the file without its last page and a half. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mg_opus.h"
#include "ogg_opus.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { BYTES = 80 };   /* 32 kbit/s */

static int16_t s_sound[16000 * 20], s_heard[16000 * 20];
static uint8_t s_file[200000];

/* A page at a time, as from a card. */
static int play(size_t len)
{
    mg_opus_dec_t decoder;
    CHECK(mg_opus_dec_init(&decoder));
    int packets = 0;
    for (size_t at = OGG_OPUS_HEAD_BYTES; at < len; at += OGG_OPUS_PAGE_BYTES(OGG_OPUS_PAGE_PACKETS, BYTES)) {
        ogg_opus_t page;
        const uint8_t *packet;
        size_t left = len - at, whole = OGG_OPUS_PAGE_BYTES(OGG_OPUS_PAGE_PACKETS, BYTES);
        if (!ogg_opus_open_page(&page, s_file + at, left < whole ? left : whole)) break;
        for (size_t n; (n = ogg_opus_next(&page, &packet)); packets++) {
            CHECK(n == BYTES);
            CHECK(mg_opus_decode(&decoder, packet, n, s_heard + packets * MG_OPUS_FRAME_SAMPLES, MG_OPUS_FRAME_SAMPLES) == MG_OPUS_FRAME_SAMPLES);
        }
    }
    return packets;
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    FILE *f = fopen(argv[1], "rb");
    size_t frames = fread(s_sound, 2, sizeof(s_sound) / 2, f) / MG_OPUS_FRAME_SAMPLES;
    fclose(f);

    mg_opus_enc_t encoder;
    CHECK(mg_opus_enc_init(&encoder));
    size_t len = ogg_opus_write_head(s_file, 1234);
    CHECK(len == OGG_OPUS_HEAD_BYTES);
    uint32_t number = 0;
    for (size_t frame = 0; frame < frames;) {
        unsigned count = frames - frame < OGG_OPUS_PAGE_PACKETS ? frames - frame : OGG_OPUS_PAGE_PACKETS;
        uint8_t *packets = s_file + len + OGG_OPUS_PAGE_BYTES(count, 0);
        for (unsigned i = 0; i < count; i++, frame++) {
            CHECK(mg_opus_encode_to(&encoder, s_sound + frame * MG_OPUS_FRAME_SAMPLES, packets + i * BYTES, BYTES) == BYTES);
        }
        ogg_opus_write_page(s_file + len, 1234, number++, frame, count, BYTES, frame == frames);
        len += OGG_OPUS_PAGE_BYTES(count, BYTES);
    }
    f = fopen(argv[2], "wb");
    CHECK(fwrite(s_file, 1, len, f) == len);
    fclose(f);

    int packets = play(len);
    CHECK(packets == (int)frames);
    double error = 0, power = 0;   /* the decoder is 2.5 ms late */
    for (size_t i = 0; i < (frames - 1) * MG_OPUS_FRAME_SAMPLES; i++) {
        double d = s_heard[i + 40] - s_sound[i];
        error += d * d;
        power += (double)s_sound[i] * s_sound[i];
    }
    CHECK(10 * log10(power / error) > 10);
    printf("%d %d\n", packets, play(len - OGG_OPUS_PAGE_BYTES(OGG_OPUS_PAGE_PACKETS, BYTES) * 3 / 2));
    return 0;
}
