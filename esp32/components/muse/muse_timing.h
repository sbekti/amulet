/* The charm's power timings, and test values for them (Settings > Developer, ">timing" on the console). As Android's
 * dumpsys battery and settings put: a test value is held in RAM, ends by itself, and hides the kept one meanwhile. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    MUSE_TIMING_NAP,            /* s in low power until the radios turn off that don't stay on (muse_radio_nap) */
    MUSE_TIMING_SAVER_NAP,      /* the same in Battery Saver */
    MUSE_TIMING_SAVER_SCREEN,   /* s without use until the screen turns off in Battery Saver, at most */
    MUSE_TIMING_SAVER_CODECS,   /* s without sound until the codecs turn off in Battery Saver */
    MUSE_TIMING_FLASHLIGHT,     /* s without a touch until the flashlight goes off (SOS: five times that) */
    MUSE_TIMING_COUNT,
} muse_timing_t;

/* The value in force. Any task. */
int muse_timing_s(muse_timing_t timing);

/* A test value for all of them together ends MUSE_TIMING_TEST_S after the last one set, or at a restart. False: no such
 * name, or not 1 to 3600 s. */
#define MUSE_TIMING_TEST_S (15 * 60)
bool muse_timing_test(const char *name, int seconds);
void muse_timing_reset(void);
/* s until the test values end; 0: there are none. */
int muse_timing_test_left_s(void);
/* {"nap":60,...,"test_left_s":0} */
void muse_timing_json(char *out, size_t cap);
