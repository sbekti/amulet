#pragma once

/* How a screen of the charm comes in (muse_charm_slide_in), the same everywhere. */
typedef enum {
    MUSE_CHARM_STAY,   /* it's there at once */
    MUSE_CHARM_OPEN,   /* from the right */
    MUSE_CHARM_BACK,   /* from the left: what it was opened from */
    MUSE_CHARM_UP,     /* from the bottom: home, the apps list, and what Quick Settings covered */
    MUSE_CHARM_DOWN,   /* from the top: Quick Settings */
} muse_charm_move_t;
