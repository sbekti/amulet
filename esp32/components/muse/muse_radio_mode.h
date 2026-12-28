#pragma once

/*
 * A start of the charm for one radio app: only the screen, the buttons and that app, without Muse, Bluetooth and the link, so the
 * app's device (muse_spectrum.h, muse_radio.h) has the radio. A planned restart opens it (muse_restart_radio_mode()), and another
 * ends it when the app closes. Any other restart, or a crash, is a normal start.
 */

#include <stdbool.h>
#include <stddef.h>

#include "sdkconfig.h"

#include "muse_restart.h"

/* A device's state, as its app has it: its own, or what the restart would cut short. */
enum {
    MUSE_RADIO_OFF, MUSE_RADIO_RUNNING, MUSE_RADIO_FAILED, MUSE_RADIO_IN_CALL, MUSE_RADIO_TIMER_RUNS, MUSE_RADIO_MUSIC_PLAYS,
    MUSE_RADIO_NOTE_WAITS, MUSE_RADIO_UPDATING, MUSE_RADIO_RECORDS, MUSE_RADIO_STATES,
};

/* own: the device's OFF, RUNNING or FAILED. Only OFF can wait for something. */
int muse_radio_mode_state(int own);
/* Restarts for the installed app that runs now, after prepare (NULL: nothing), which has Wi-Fi and may take seconds: if a call
 * began or the app closed meanwhile, it doesn't restart. Again in the mode, it goes without prepare. 0, or CAPABILITY_BUSY. */
int muse_radio_mode_start(int own, muse_restart_why_t why, void (*prepare)(void));
/* That restart is on its way. */
bool muse_radio_mode_restarting(void);
/* The app it is or was for, and whether that is open. */
const char *muse_radio_mode_app(void);
bool muse_radio_mode_app_open(void);

/* main/muse_glue.c: a restart would harm an update, and the app that runs ("": none). */
bool muse_radio_mode_updating(void);
void muse_radio_mode_running_app(char *id, size_t cap);
