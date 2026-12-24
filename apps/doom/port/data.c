/* The game data, read in place.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "doomtype.h"
#include "pico.h"
#include "port.h"
#include "w_file.h"
#include "w_wad.h"

const uint8_t *doom_data;
const uint8_t *whd_map_base;
extern wad_file_class_t memory_wad_file;
static wad_file_t file = {.file_class = &memory_wad_file, .path = "doom1.whx"};

static wad_file_t *open_data(const char *path)
{
    if (!doom_data || memcmp(doom_data, "IWHX", 4)) panic("The game data is missing");
    whd_map_base = file.mapped = doom_data;
    return &file;
}

static void close_data(wad_file_t *wad) {}

static size_t read_data(wad_file_t *wad, unsigned int offset, void *buffer, size_t len)
{
    memcpy(buffer, wad->mapped + offset, len);
    return len;
}

wad_file_class_t memory_wad_file = {open_data, close_data, read_data};
