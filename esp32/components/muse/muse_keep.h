#pragma once

/*
 * Time the charm keeps for an app that has closed (sys_keep): a countdown, which rings when it's over, a stopwatch, or alarms at
 * times of day (sys_alarms). One for each app. It goes on through sleep and, while the clock is known, a restart. Any task.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum { MUSE_KEEP_NONE, MUSE_KEEP_COUNTDOWN, MUSE_KEEP_STOPWATCH, MUSE_KEEP_ALARM } muse_keep_kind_t;

#define MUSE_KEEP_ALARMS 8

typedef struct {
    char app[32], name[48], text[32];   /* the app's id and name; what to say once a countdown is over */
    uint8_t kind, state;
    bool utc;     /* as saved: at is UTC in ms, until the clock is known */
    int64_t at;   /* a countdown's end, or a stopwatch's start, in esp_timer's us */
    /* Alarms (docs/superpowers/specs/2026-12-26-alarm-design.md), in Unix seconds. Older firmware's records end before them. */
    int64_t from;    /* what was due until then is dealt with; 0: from when the clock is known */
    int64_t again;   /* a snooze, or the next try; 0: none */
    int32_t alarms[MUSE_KEEP_ALARMS];   /* as sys_alarms has them */
    int16_t rang;    /* the time of day of the last to ring, in minutes */
    uint8_t tries;   /* how often it rang without an answer */
    uint8_t count;   /* of alarms */
    uint8_t ended;   /* a bit for each that the last try turned off */
} muse_keep_t;

/* What was kept before a restart. Once, after muse_clock_init(). */
void muse_keep_start(void);
typedef enum { MUSE_KEEP_KEPT, MUSE_KEEP_NO_ROOM /* for another app */, MUSE_KEEP_NOT_SAVED } muse_keep_result_t;
/* Keeps ms, left or so far, for app in place of what it had. Unless it returns KEPT, nothing changed. MUSE_KEEP_NONE: nothing.
 * That is always KEPT: if the flash fails, a restart brings the time back. */
muse_keep_result_t muse_keep_set(const char *app, const char *name, muse_keep_kind_t kind, int32_t ms, const char *text);
/* An alarm is the minute of the day, the days << 16 (bit 0 is Monday, none: once), and 1 << 24 if it's on. */
bool muse_keep_alarms_valid(const int32_t *alarms, int count);
/* Keeps these valid alarms for app, in place of those it had; none forgets the app. Unless it returns KEPT, nothing changed. */
muse_keep_result_t muse_keep_set_alarms(const char *app, const char *name, const int32_t *alarms, int count);
/* How many are kept for app, as they are now: one that rings once is off after it did. */
int muse_keep_alarms(const char *app, int32_t out[MUSE_KEEP_ALARMS]);
/* The next alarm's minute of the day, if it's due within a day. */
bool muse_keep_next_alarm(int *minute);
/* The clock or the zone was set. Doesn't block. */
void muse_keep_clock_changed(void);
/* Forgets every app's. */
void muse_keep_forget(void);
/* False: nothing is kept for app. */
bool muse_keep_get(const char *app, muse_keep_t *out);
/* Left, 0 once it's over, or so far. */
int32_t muse_keep_ms(const muse_keep_t *k);
/* The app on the screen, "" for none: it says itself that its time is over. */
void muse_keep_on_screen(const char *app);
/* A countdown just over, or an alarm, once each. */
bool muse_keep_due(muse_keep_t *out);
/* The person has seen that app's is over, or stopped its alarm. */
void muse_keep_seen(const char *app);
/* That app's alarm rings again in 10 minutes. */
void muse_keep_snooze(const char *app);
/* The one to show: one that's over and not seen yet, else the next to end, else a stopwatch. An alarm only while it's snoozed or if
 * nobody answered it, as a countdown. */
bool muse_keep_first(muse_keep_t *out);
/* Whole seconds before a countdown or an alarm can wake the charm. -1 if none, 0 if due or waiting for the clock. */
int muse_keep_wake_in_s(void);
