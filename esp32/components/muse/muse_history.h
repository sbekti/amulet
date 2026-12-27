/* What the charm did, for working out where the battery went: the screen, apps, talks, connections and the battery, each
 * with its time. Kept in PSRAM until a restart, never in flash, and never sent to Muse: which apps run is the owner's own
 * matter. "amulet history" reads it. A no-op on other boards. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "muse_state.h"

typedef enum {
    MUSE_HISTORY_BOOT,      /* esp_reset_reason() */
    MUSE_HISTORY_SCREEN,    /* 0 off, 1 dim, 2 on; text: why, if known */
    MUSE_HISTORY_APP,       /* 1 one runs; text: its id */
    MUSE_HISTORY_TALK,      /* 1 while listening, thinking or speaking */
    MUSE_HISTORY_SOUND,     /* 1 the codecs are on */
    MUSE_HISTORY_WIFI,      /* 1 connected */
    MUSE_HISTORY_NAP,       /* 1 Wi-Fi off while the charm sleeps */
    MUSE_HISTORY_MUSE,      /* 1 a session with Muse */
    MUSE_HISTORY_POWER,     /* 0 battery, 1 USB, 2 charging, 3 charged */
    MUSE_HISTORY_BATTERY,   /* percent */
    MUSE_HISTORY_SAVER,     /* 1 Battery Saver */
    MUSE_HISTORY_KINDS,
} muse_history_kind_t;

typedef struct {
    uint32_t at_ds;   /* tenths of a second since boot */
    uint8_t kind;
    uint8_t value;
    uint16_t mv;      /* the battery's, as last read */
    char text[16];    /* "" or cut to fit */
} muse_history_event_t;

#if CONFIG_MUSE_CHARM_UI
/* KB of PSRAM for it; 0 keeps none. A new size starts it over, from how things are now. False: no room, nothing changed. */
bool muse_history_set_size(int kb);
/* Any task, also in a critical section. Written only if it's a change. text: NULL for none. */
void muse_history_note(muse_history_kind_t kind, int value, const char *text);
void muse_history_note_power(const muse_power_t *power);
/* The first event from *seq on, whose number it puts there. False: none yet. */
bool muse_history_read(uint32_t *seq, muse_history_event_t *out);
/* The number the next event gets. */
uint32_t muse_history_next(void);
/* One event as a line, and the line after a batch: where to go on, and what tells the time of its events. */
#define MUSE_HISTORY_LINE 192
void muse_history_event_line(char line[MUSE_HISTORY_LINE], const char *tag, uint32_t seq, const muse_history_event_t *event);
void muse_history_end_line(char line[MUSE_HISTORY_LINE], uint32_t next, int before);
/* For the console: up to 32 events from seq on, a line each, then where to go on. Before the oldest event come the
 * states it found. */
void muse_history_print(uint32_t seq);
/* How things are now, also with no room for events: the last value, or -1. text: 16 bytes, or NULL. */
int muse_history_state(muse_history_kind_t kind, char *text);
/* An owner change. */
void muse_history_clear(void);
#endif

/* Save to SD Card (muse_history_save.c), on a task of its own. */
typedef enum { MUSE_HISTORY_NOT_SAVED, MUSE_HISTORY_SAVING, MUSE_HISTORY_SAVED, MUSE_HISTORY_NOT_WRITTEN } muse_history_saved_t;
#if CONFIG_MUSE_MUSIC
/* Now and then: saves once a batch has gathered. */
void muse_history_save_tick(void);
/* At once, waiting up to wait_ms for it: before a restart or a power-off, or as it's switched on. */
void muse_history_save_now(int wait_ms);
muse_history_saved_t muse_history_save_result(void);
#else
static inline void muse_history_save_tick(void) {}
static inline void muse_history_save_now(int wait_ms) { (void)wait_ms; }
static inline muse_history_saved_t muse_history_save_result(void) { return MUSE_HISTORY_NOT_SAVED; }
#endif

#if !CONFIG_MUSE_CHARM_UI
static inline void muse_history_note(muse_history_kind_t kind, int value, const char *text)
{
    (void)kind; (void)value; (void)text;
}
static inline void muse_history_note_power(const muse_power_t *power) { (void)power; }
#endif
