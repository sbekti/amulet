#pragma once

/*
 * Time the charm keeps for an app that has closed (sys_keep): a countdown, which rings when it's over, or a stopwatch.
 * One for each app. It goes on through sleep and, while the clock is known, a restart. Any task.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum { MUSE_KEEP_NONE, MUSE_KEEP_COUNTDOWN, MUSE_KEEP_STOPWATCH } muse_keep_kind_t;

typedef struct {
    char app[32], name[48], text[32];   /* the app's id and name; what to say once a countdown is over */
    uint8_t kind, state;
    bool utc;     /* as saved: at is UTC in ms, until the clock is known */
    int64_t at;   /* a countdown's end, or a stopwatch's start, in esp_timer's us */
} muse_keep_t;

/* What was kept before a restart. Once, after muse_clock_init(). */
void muse_keep_start(void);
/* Keeps ms, left or so far, for app in place of what it had; MUSE_KEEP_NONE: nothing. False: no room for another app. */
bool muse_keep_set(const char *app, const char *name, muse_keep_kind_t kind, int32_t ms, const char *text);
/* Forgets every app's. */
void muse_keep_forget(void);
/* False: nothing is kept for app. */
bool muse_keep_get(const char *app, muse_keep_t *out);
/* Left, 0 once it's over, or so far. */
int32_t muse_keep_ms(const muse_keep_t *k);
/* The app on the screen, "" for none: it says itself that its time is over. */
void muse_keep_on_screen(const char *app);
/* A countdown just over, once each. */
bool muse_keep_due(muse_keep_t *out);
/* The person has seen that app's is over. */
void muse_keep_seen(const char *app);
/* The one to show: one that's over and not seen yet, else the next to end, else a stopwatch. */
bool muse_keep_first(muse_keep_t *out);
/* Whole seconds before a countdown can wake the charm. -1 if none, 0 if due or waiting for the clock. */
int muse_keep_wake_in_s(void);
