/* Records speech to .opus files on the microSD card, and plays them (docs/superpowers/specs/2026-12-26-recorder-design.md). Apps control
 * it through the "recorder" device. The voice task brings the microphones' sound and plays the recordings'. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_RECORDER_APP "recorder"

#if CONFIG_MUSE_RECORDER
/* Registers the device. The card and the memory are only taken while an app has it open or something is recorded. */
void muse_recorder_init(void);

/* Something is recorded, or the recording is paused: Talk, calls and other sounds wait. Any task. */
bool muse_recorder_on(void);

/* The seconds recorded so far, for Home. -1: nothing is recorded. */
int muse_recorder_seconds(void);

/* Before Talk, a call or what else needs the microphones: true while something is recorded, and an alert says so. */
bool muse_recorder_refuses(void);
/* Once for that alert. */
bool muse_recorder_refused(void);

/* The voice task: it wants the microphones' sound now, 16 kHz mono, and here it is. Never blocks on the card. */
bool muse_recorder_listens(void);
void muse_recorder_hear(const int16_t *pcm, size_t frames);

/* The power may be cut soon: writes what there is with the next second. */
void muse_recorder_hurry(void);
/* Saves what is recorded, before the power goes. Up to wait_ms. */
void muse_recorder_finish(int wait_ms);

/* Once for each recording that ended by itself, or couldn't be deleted or renamed: why, for an alert. Else NULL. */
#define MUSE_RECORDER_NOT_CHANGED "Try again. Your charm needs the card with this recording."
const char *muse_recorder_problem(void);

/* The recordings, the newest first: a line each with the name and the length in seconds, in heap_caps memory the caller frees. NULL
 * before they were read. */
char *muse_recorder_text(size_t *len);
#else
static inline bool muse_recorder_on(void) { return false; }
static inline int muse_recorder_seconds(void) { return -1; }
static inline bool muse_recorder_refuses(void) { return false; }
static inline bool muse_recorder_refused(void) { return false; }
static inline void muse_recorder_hurry(void) {}
static inline bool muse_recorder_listens(void) { return false; }
static inline void muse_recorder_hear(const int16_t *pcm, size_t frames) { (void)pcm; (void)frames; }
static inline void muse_recorder_finish(int wait_ms) { (void)wait_ms; }
static inline const char *muse_recorder_problem(void) { return NULL; }
#endif

#ifdef __cplusplus
}
#endif
