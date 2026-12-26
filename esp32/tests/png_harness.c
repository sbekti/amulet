/* Reads an RGB565 picture (WIDTH HEIGHT) and writes its PNG, for test_muse_png.py. With a third argument, writing fails
 * after that many calls. */
#include <stdio.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "muse_png.h"

static int s_left = -1, s_blocks;

void *heap_caps_malloc(size_t size, int caps)
{
    (void)caps;
    s_blocks++;
    return malloc(size);
}
void heap_caps_free(void *p) { s_blocks -= p != NULL; free(p); }

static bool put(void *to, const void *data, size_t len)
{
    if (!s_left) return false;
    s_left -= s_left > 0;
    return fwrite(data, 1, len, to) == len;
}

int main(int argc, char **argv)
{
    int width = atoi(argv[1]), height = atoi(argv[2]);
    if (argc > 3) s_left = atoi(argv[3]);
    size_t count = (size_t)width * height;
    uint16_t *pixels = malloc(count * 2);
    if (fread(pixels, 2, count, stdin) != count) return 2;
    bool ok = muse_png_write(pixels, width, height, put, stdout);
    free(pixels);
    if (s_blocks) return 3;
    return ok ? 0 : 1;
}
