#pragma once

/* Pure helpers for the radio device (muse_radio.h): no ESP-IDF here, so the
 * host tests can check them. */

#include <stddef.h>
#include <stdint.h>

#define MUSE_RADIO_NETS 24
#define MUSE_RADIO_CHANNELS 13

typedef struct {
    char ssid[33];        /* empty: hidden */
    uint8_t bssid[6];
    uint8_t channel;
    uint8_t auth;
    int8_t rssi;
    uint8_t reserved[2];
} muse_radio_net_t;

typedef struct {
    uint32_t channel[MUSE_RADIO_CHANNELS];
    uint32_t packets;
    uint8_t busiest;      /* 1..13, 0 before any packet */
} muse_radio_channels_t;

/* Hex text to bytes: the byte count, or -1 on odd length, a bad digit, or no room. */
int muse_radio_hex_decode(const char *hex, uint8_t *out, size_t cap);

/* Strongest first, at most n; ties by SSID. */
void muse_radio_sort_nets(muse_radio_net_t *nets, int n);
