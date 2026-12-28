#pragma once

/*
 * The apps API's radio device, for any app that needs the 2.4 GHz radio: the Wi-Fi networks nearby, and how many Wi-Fi frames each
 * channel carries. It works in a start of its own (muse_radio_mode.h). Receive only: its scans are passive.
 */

#include <stdbool.h>
#include <stdint.h>

#include "sdkconfig.h"

#define MUSE_RADIO_DEVICE "radio"
#define MUSE_RADIO_NETS 24
#define MUSE_RADIO_CHANNELS 13

/* What /radio/networks and /radio/channels give an app (muse_apps/sdk/api/README.md): keep their layout. */
typedef struct {
    char ssid[33];        /* empty: hidden */
    uint8_t bssid[6];
    uint8_t channel;
    uint8_t auth;         /* wifi_auth_mode_t */
    int8_t rssi;
    uint8_t reserved[2];
} muse_radio_net_t;
_Static_assert(sizeof(muse_radio_net_t) == 44, "apps read it");

typedef struct {
    uint32_t frames[MUSE_RADIO_CHANNELS];   /* since the monitoring began */
    uint32_t total;
    uint32_t busiest;     /* 1 to 13. 0: no frame yet */
} muse_radio_channels_t;
_Static_assert(sizeof(muse_radio_channels_t) == 60, "apps read it");

#if CONFIG_MUSE_RADIO
/* This start is for this device. */
bool muse_radio_mode(void);
void muse_radio_register(void);
/* In the mode: starts the radio. */
void muse_radio_listen(void);
/* The networks of the last scan, the strongest first. How many. */
int muse_radio_nets(muse_radio_net_t nets[MUSE_RADIO_NETS]);
void muse_radio_channels(muse_radio_channels_t *channels);
#else
static inline bool muse_radio_mode(void) { return false; }
static inline void muse_radio_listen(void) {}
#endif
