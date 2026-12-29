#pragma once

/* What moves nearby, by the Wi-Fi it disturbs: the apps API's device "sensing". It pings the router 30 times a second and compares
 * how the answers arrive (muse_sensing_core.h). It runs while an app asks, and needs the Wi-Fi connected. */

#include <stdint.h>

#include "muse_sensing_core.h"

#define MUSE_SENSING_DEVICE "sensing"

typedef enum {
    MUSE_SENSING_STARTS,    /* the first two seconds, or after the network changed */
    MUSE_SENSING_RUNS,
    MUSE_SENSING_NO_WIFI,
    MUSE_SENSING_TOO_FEW,   /* the router answers too rarely */
    MUSE_SENSING_STATES,
} muse_sensing_state_t;

/* The file "/sensing/levels". */
typedef struct {
    int32_t state;
    int32_t row;                          /* counts the levels: another number, new ones */
    uint8_t levels[MUSE_SENSING_BINS];
} muse_sensing_t;

void muse_sensing_register(void);
/* What it heard last. It goes on for two seconds: ask again to keep it. Any task. */
void muse_sensing_read(muse_sensing_t *out);
