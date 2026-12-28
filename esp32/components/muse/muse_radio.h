#pragma once

/* The radio device (devices/radio): the 2.4 GHz radio for diagnostics apps.
 * Like Spectrum, it takes a planned restart into a mode of its own and closes
 * with a normal restart, without Muse, Wi-Fi, Bluetooth or the link. The app
 * owns the radio logic; the firmware only scans, transmits raw frames it is
 * given, advertises payloads it is given, and counts frames per channel. */

#include <stdbool.h>

#include "sdkconfig.h"

#include "muse_radio_util.h"

#define MUSE_RADIO_APP "radio"

/* The device's actions, in order. The reading is state, job, count, names,
 * target, channel, in that order. */
enum {
    MUSE_RADIO_ACT_STOP,      /* no params: stop the current job */
    MUSE_RADIO_ACT_START,     /* no params: scan, then restart into radio mode */
    MUSE_RADIO_ACT_SCAN,      /* no params: rescan, in radio mode */
    MUSE_RADIO_ACT_MONITOR,   /* no params: count frames per channel */
    MUSE_RADIO_ACT_TRANSMIT,  /* channel, count (0: until stopped), interval ms; frame bytes as hex text; a call while it runs changes the frame */
    MUSE_RADIO_ACT_ADVERTISE, /* interval ms; payload bytes as hex text; a call while it runs changes the payload */
};

#if CONFIG_MUSE_RADIO
bool muse_radio_mode(void);
void muse_radio_register(void);
/* In the mode: starts the radio and its worker, or sets the failed state. */
void muse_radio_listen(void);
/* The app that asked for this radio mode, or "radio" if none did. */
const char *muse_radio_app_id(void);
int muse_radio_nets(muse_radio_net_t *out, int max);
int muse_radio_channels(muse_radio_channels_t *out);
/* A restart would harm an update in progress; the same shared check Spectrum
 * uses (muse_glue.c), not a radio-only condition. */
bool muse_radio_updating(void);
bool muse_radio_app_open(void);
/* The app now in front, for the run loop (muse_glue.c). */
void muse_radio_running_id(char *out, size_t cap);
bool muse_radio_scan(void (*each)(const muse_radio_net_t *net));
#else
static inline bool muse_radio_mode(void) { return false; }
#endif
