#pragma once

/*
 * The always-on dim state's rule, pure C (tests/test_ambient.py), for CONFIG_MUSE_AMBIENT:
 * when the screen's timeout passes, whether it dims (and with what look) or goes dark.
 *
 * An app that opted in (sys_ambient) dims with its own look. The standby clock shows over an app
 * that only keeps the screen awake, and whenever the screen stays on: the setting for it applies
 * (Display > Standby Clock), or the timeout is "Never". Anything else goes dark.
 */

#include <stdbool.h>

#define MUSE_AMBIENT_NEVER_S 60   /* the timeout when the setting is "Never" */

typedef enum { MUSE_DIM_NONE, MUSE_DIM_APP, MUSE_DIM_CLOCK } muse_dim_look_t;

typedef struct {
    bool app_open;        /* an app (not the apps list) is running on the app view */
    bool app_ambient;     /* it called sys_ambient(1) */
    bool app_keep_awake;  /* it called sys_keep_awake(1) */
    bool stays_on;        /* the standby clock's setting applies, or the timeout is "Never" */
    bool saver;           /* Battery Saver: always dark */
} muse_ambient_in_t;

/* At the timeout: the dim look to show, or MUSE_DIM_NONE for dark. */
muse_dim_look_t muse_ambient_look(const muse_ambient_in_t *in);
/* Seconds of no input before the screen dims or darkens: sleep_s, or MUSE_AMBIENT_NEVER_S for 0. */
int muse_ambient_timeout_s(int sleep_s);
/* Brightness while idle: fades to minimum for the last min(7 s, timeout / 5) before panel sleep; touch still acts. */
int muse_idle_brightness(int target, int minimum, int timeout_s, float idle_s);
