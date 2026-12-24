/* Plays one short .opus file (ogg_opus.h) from memory, for apps (docs/superpowers/specs/2026-12-23-sampler-design.md). The voice task plays its sound
 * while Muse is idle, ahead of any music. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_CLIP_BYTES_MAX (64 * 1024)
#define MUSE_CLIP_HZ 16000

typedef enum {
    MUSE_CLIP_ENDED,
    MUSE_CLIP_CUT,      /* another clip, muse_clip_stop() or Muse came first */
    MUSE_CLIP_BAD,      /* no such file, or without sound */
} muse_clip_result_t;

/* Called once for each clip that muse_clip_play() took, from any task. */
typedef void (*muse_clip_done_t)(int32_t id, muse_clip_result_t result);

#if CONFIG_MUSE_CLIP
/* Before the voice task and any app. */
void muse_clip_init(void);

/* Copies the clip and plays it at once, instead of the one that plays. `id` is above 0, and new for each clip. False without
 * memory. */
bool muse_clip_play(const void *opus, size_t len, int32_t id, muse_clip_done_t done);
void muse_clip_stop(void);

/* A native app's own sound, ahead of clips: `read` is called on the voice task, as muse_clip_read() is, until another
 * or NULL takes its place. No call to the old one still runs when this returns. */
typedef void (*muse_clip_source_t)(int16_t *pcm, size_t frames);
void muse_clip_set_source(muse_clip_source_t read);

/* The speaker and its codec are needed, even with the screen asleep. Any task. */
bool muse_clip_playing(void);

/* The voice task's next `frames` of mono sound, silence while the clip loads, at MUSE_CLIP_HZ. False: no clip plays. */
bool muse_clip_read(int16_t *pcm, size_t frames);
#else
static inline void muse_clip_init(void) {}
static inline void muse_clip_stop(void) {}
static inline bool muse_clip_playing(void) { return false; }
static inline bool muse_clip_read(int16_t *pcm, size_t frames) { (void)pcm; (void)frames; return false; }
#endif

#ifdef __cplusplus
}
#endif
