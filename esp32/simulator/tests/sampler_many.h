/* More pads than Sampler keeps, and an odd number of them, for sampler_many_app_harness.c. */
#pragma once

static const unsigned char many_sounds[41];
static const struct {
    const char *name, *icon;
    const unsigned char *opus;
    int opus_size;
    const art_t *art;
} PADS[] = {
    {"Pad 1", "", many_sounds + 0, 1, 0},
    {"Pad 2", "", many_sounds + 1, 1, 0},
    {"Pad 3", "", many_sounds + 2, 1, 0},
    {"Pad 4", "", many_sounds + 3, 1, 0},
    {"Pad 5", "", many_sounds + 4, 1, 0},
    {"Pad 6", "", many_sounds + 5, 1, 0},
    {"Pad 7", "", many_sounds + 6, 1, 0},
    {"Pad 8", "", many_sounds + 7, 1, 0},
    {"Pad 9", "", many_sounds + 8, 1, 0},
    {"Pad 10", "", many_sounds + 9, 1, 0},
    {"Pad 11", "", many_sounds + 10, 1, 0},
    {"Pad 12", "", many_sounds + 11, 1, 0},
    {"Pad 13", "", many_sounds + 12, 1, 0},
    {"Pad 14", "", many_sounds + 13, 1, 0},
    {"Pad 15", "", many_sounds + 14, 1, 0},
    {"Pad 16", "", many_sounds + 15, 1, 0},
    {"Pad 17", "", many_sounds + 16, 1, 0},
    {"Pad 18", "", many_sounds + 17, 1, 0},
    {"Pad 19", "", many_sounds + 18, 1, 0},
    {"Pad 20", "", many_sounds + 19, 1, 0},
    {"Pad 21", "", many_sounds + 20, 1, 0},
    {"Pad 22", "", many_sounds + 21, 1, 0},
    {"Pad 23", "", many_sounds + 22, 1, 0},
    {"Pad 24", "", many_sounds + 23, 1, 0},
    {"Pad 25", "", many_sounds + 24, 1, 0},
    {"Pad 26", "", many_sounds + 25, 1, 0},
    {"Pad 27", "", many_sounds + 26, 1, 0},
    {"Pad 28", "", many_sounds + 27, 1, 0},
    {"Pad 29", "", many_sounds + 28, 1, 0},
    {"Pad 30", "", many_sounds + 29, 1, 0},
    {"Pad 31", "", many_sounds + 30, 1, 0},
    {"Pad 32", "", many_sounds + 31, 1, 0},
    {"Pad 33", "", many_sounds + 32, 1, 0},
    {"Pad 34", "", many_sounds + 33, 1, 0},
    {"Pad 35", "", many_sounds + 34, 1, 0},
    {"Pad 36", "", many_sounds + 35, 1, 0},
    {"Pad 37", "", many_sounds + 36, 1, 0},
    {"Pad 38", "", many_sounds + 37, 1, 0},
    {"Pad 39", "", many_sounds + 38, 1, 0},
    {"Pad 40", "", many_sounds + 39, 1, 0},
    {"Pad 41", "", many_sounds + 40, 1, 0},
};
