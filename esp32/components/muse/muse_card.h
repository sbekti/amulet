/* The microSD card (FAT32), for all that use it: mounted while at least one has it open. FatFs locks each call, so several
 * tasks can read and write at once. A card put in meanwhile can't be harmed: it answers only once it's started up, which
 * is what the next mount does. */
#pragma once

#include <stdbool.h>

/* What to do when something couldn't be saved on it. */
#define MUSE_CARD_ADVICE "Insert a microSD card formatted as FAT32, with free space."

/* Once, before the rest. */
void muse_card_init(void);
/* Any task with some 4 KB of stack. False: no card answers, or it isn't FAT32. Each true wants a close, files first. */
bool muse_card_open(void);
void muse_card_close(void);
/* Makes a new file (a FIL) to write, FOLDER/NAME_20261226-143015.EXTENSION, with -2 and so on after it if there is one. */
#define MUSE_CARD_PATH 80
bool muse_card_new_file(void *file, char path[MUSE_CARD_PATH], const char *folder, const char *name, const char *extension);
