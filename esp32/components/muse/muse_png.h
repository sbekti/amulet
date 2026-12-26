#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Takes the next bytes of the file. False ends it. */
typedef bool (*muse_png_put_t)(void *to, const void *data, size_t len);

/* An RGB565 picture as a PNG. Takes some 170 KB of PSRAM meanwhile. False: no memory, or put() said so. */
bool muse_png_write(const uint16_t *pixels, int width, int height, muse_png_put_t put, void *to);
