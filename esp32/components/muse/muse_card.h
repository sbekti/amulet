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
