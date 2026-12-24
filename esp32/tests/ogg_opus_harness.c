/* The .opus reader (components/libopus/ogg_opus.c) for test_clip.py: a file's packets, then the file damaged in many ways. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ogg_opus.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

/* Its packets, each inside the file. */
static int packets(const uint8_t *data, size_t len)
{
    ogg_opus_t o;
    const uint8_t *packet;
    int count = 0;
    if (!ogg_opus_open(&o, data, len)) return -1;
    for (size_t n; (n = ogg_opus_next(&o, &packet)); count++) CHECK(packet > data && packet + n <= data + len);
    return count;
}

int main(int argc, char **argv)
{
    static uint8_t file[65536];
    CHECK(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    size_t len = fread(file, 1, sizeof(file), f);
    fclose(f);
    ogg_opus_t o;
    CHECK(ogg_opus_open(&o, file, len));
    printf("%d packets, %u samples after %u\n", packets(file, len), (unsigned)o.samples, (unsigned)o.skip);
    srand(1);
    for (size_t cut = 0; cut < len; cut += 1 + cut / 40) {     /* exactly as long, for the sanitizer */
        uint8_t *part = malloc(cut ? cut : 1);
        memcpy(part, file, cut);
        packets(part, cut);
        free(part);
    }
    uint8_t *bad = malloc(len);
    for (int i = 0; i < 20000; i++) {
        memcpy(bad, file, len);
        for (int k = 0; k < 4; k++) bad[(size_t)rand() % (k < 2 ? 200 : len)] = (uint8_t)rand();
        packets(bad, len);
    }
    free(bad);
    return 0;
}
