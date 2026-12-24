#pragma once

/*
 * The radio as a 2.4 GHz analyzer, for the Spectrum app (docs/superpowers/specs/2026-12-23-spectrum-design.md). Its samples only
 * land in one 64 KB block of internal RAM, so listening takes a planned restart into a mode of its own: the screen, the buttons
 * and that app, without Wi-Fi, Bluetooth and Muse. Any other restart, or a crash, is a normal start.
 */

#include <stdbool.h>

#include "sdkconfig.h"

#include "muse_spectrum_dsp.h"

#define MUSE_SPECTRUM_APP "spectrum"        /* the app's id, and the device's name */
#define MUSE_SPECTRUM_RAM 0x3FCD0000        /* a bank of SRAM. Any other start keeps its DMA pool there (main.c) */
#define MUSE_SPECTRUM_RAM_BYTES 0x10000

#if CONFIG_MUSE_SPECTRUM
/* This start is for listening. From the first constructor on. */
bool muse_spectrum_mode(void);
/* The apps API's spectrum device: its state, and the restart into the mode. */
void muse_spectrum_register(void);
/* In the mode: starts the radio, and listens until the restart. */
void muse_spectrum_listen(void);
/* In the mode: what the whole screen says without the app over it. */
void muse_spectrum_cover(const char *text);
/* What was heard since the last time. 0: nothing yet. Negative: the radio doesn't work. */
int muse_spectrum_read(muse_spectrum_sweep_t *sweep);
/* The networks heard just before the restart into the mode, the strongest first. */
typedef struct {
    int8_t rssi;
    uint8_t channel;
    char name[33];   /* empty: hidden */
} muse_spectrum_ssid_t;
#define MUSE_SPECTRUM_SSIDS 24
int muse_spectrum_ssids(const muse_spectrum_ssid_t **list);
/* As muse_spectrum_read(), for how often each level occurs. */
int muse_spectrum_read_density(muse_spectrum_density_t density);
/* main/muse_glue.c: a restart would harm an update, the app is open, and each access point in reach. */
bool muse_spectrum_updating(void);
bool muse_spectrum_app_open(void);
void muse_spectrum_scan(void (*each)(int8_t rssi, uint8_t channel, const char *ssid));
#else
static inline bool muse_spectrum_mode(void) { return false; }
#endif
