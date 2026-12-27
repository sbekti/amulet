/* Where the battery went: its level over the last 24 hours, what each of the last 7 days used, and what used it today. Plain code:
 * muse_battery_usage.c feeds it each battery reading, and keeps muse_usage_t in NVS. Never sent to Muse: which apps run is the owner's
 * own matter. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MUSE_USAGE_VERSION 1
#define MUSE_USAGE_HALVES 48   /* half hours */
#define MUSE_USAGE_DAYS 7
#define MUSE_USAGE_USERS 11    /* the last one: all others together */
#define MUSE_USAGE_ID 16

/* What NVS keeps. A change of it takes a new version, which starts empty. */
typedef struct {
    uint8_t version;
    uint8_t low;                 /* percent: the lowest since the cable came out */
    uint8_t charged_to;          /* percent, by the last charge; 0: none seen */
    uint8_t level[MUSE_USAGE_HALVES];                 /* by half % HALVES: 0: off; percent + 1, and CHARGED while it charged */
    uint8_t used[MUSE_USAGE_DAYS][24];                /* percent in each local hour, by day % DAYS */
    uint32_t half, day;          /* the newest: half hours UTC, and local days, since 1970 */
    uint32_t charged_at;         /* Unix seconds */
    struct {
        char id[MUSE_USAGE_ID];  /* an app's ID or a MUSE_USAGE_ name; "": free, or the others */
        uint32_t ms;
        uint32_t share;          /* thousandths of a percent of the battery */
    } users[MUSE_USAGE_USERS];   /* today's */
} muse_usage_t;

#define MUSE_USAGE_MUSE "@muse"
#define MUSE_USAGE_HOME "@home"
#define MUSE_USAGE_ASLEEP "@asleep"

/* One battery reading and what goes on at that moment. */
typedef struct {
    int64_t up_ms;               /* since the start */
    uint32_t utc;                /* Unix seconds; 0: the clock isn't set */
    uint32_t day;                /* local */
    uint8_t hour, minute;
    int pct;
    bool usb, charging, full;
    const char *user;
    bool screen, sound;
} muse_usage_now_t;

/* What isn't kept: since the last reading, and since the last percent went. Zeroed at the start. */
typedef struct {
    int64_t up_ms;
    float weight[MUSE_USAGE_USERS];
    bool going;
} muse_usage_run_t;

/* Takes a reading. True: a half hour began, a good moment to save. */
bool muse_usage_note(muse_usage_t *u, muse_usage_run_t *run, const muse_usage_now_t *now);

/* The numbers for the Battery page. */
#define MUSE_USAGE_ROWS 6
typedef struct {
    int8_t level[MUSE_USAGE_HALVES];      /* the newest last; -1: it was off */
    bool charged[MUSE_USAGE_HALVES];
    int days[MUSE_USAGE_DAYS];            /* percent used, today last; 0: nothing known */
    int average;                          /* of the days before that used some; 0: none */
    int usual;                            /* what those had used by this time; 0: fewer than 3 of them */
    int rows;
    struct {
        const char *id;                   /* in the muse_usage_t; "": the others, always last */
        int minutes, share;               /* percent of today's */
    } row[MUSE_USAGE_ROWS + 1];
} muse_usage_view_t;
void muse_usage_view(const muse_usage_t *u, int hour, int minute, muse_usage_view_t *out);
