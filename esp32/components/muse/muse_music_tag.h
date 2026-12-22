/* What an MP3 says about itself: its ID3 tag's title, artist and front cover. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ff.h"

/* A place in a file, read as the tag means it: "unsynchronised", a 00 after an FF isn't its own. */
typedef struct {
    FSIZE_t at;
    uint32_t left;      /* its bytes, or with all_count those 00 too */
    bool unsync, all_count, was_ff;
} muse_music_part_t;

typedef struct {
    char title[96], artist[96];   /* as the screen's fonts have them; empty without */
    muse_music_part_t cover;      /* a picture's file, if `left` */
    FSIZE_t sound;                /* where the tag ends */
} muse_music_tag_t;

/* Reads the tag at the file's start (ID3v2.2 to 2.4), or else the one at its end (ID3v1). */
void muse_music_tag(FIL *file, muse_music_tag_t *tag);

/* The next n bytes into out, or skipped where that's NULL. Returns how many there were. */
UINT muse_music_part_read(FIL *file, muse_music_part_t *part, void *out, UINT n);
