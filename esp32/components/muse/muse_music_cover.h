/* A song's cover, small and dark enough to read text on. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "muse_music.h"
#include "muse_music_tag.h"

/* Decodes the JPEG in a part of a file, cut to a square, into px as RGB565, row by row. Returns the square's side, at
 * most MUSE_MUSIC_COVER_PX; 0 for no JPEG the ROM's decoder takes (a progressive one), or once go_on() is false. */
int muse_music_cover_decode(FIL *file, muse_music_part_t part, uint16_t *px, bool (*go_on)(void *), void *arg);
