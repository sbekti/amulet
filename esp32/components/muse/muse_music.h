/* Plays the MP3s on the microSD card, a folder at a time (docs/superpowers/specs/2026-12-21-music-design.md).
 * Apps control it through the "music" device; the voice task plays its sound while Muse is idle. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_MUSIC_APP "music"

#if CONFIG_MUSE_MUSIC
/* Registers the "music" device. The card and the player's memory are only taken while an app has it open or a song
 * plays. */
void muse_music_init(void);

/* A song plays: the speaker and its codec are needed, even with the screen asleep. Any task. */
bool muse_music_playing(void);

/* Stops it where it is. */
void muse_music_pause(void);

/* The song that plays, without ".mp3". False: none does. Any task. */
bool muse_music_song(char *title, size_t cap);

/* The voice task's next `frames` of mono sound, silence while a song loads, and their rate. 0: nothing to play now, or an alert rings.
 * Never blocks on the card. */
int muse_music_read(int16_t *pcm, size_t frames);

/* What the device's description says a file_read of "/music" and `what` gives ("/folder", "/song", "/bars"), in heap_caps memory
 * the caller frees; NULL before there is any. "": the shown folder's songs alone, for apps from before folders. */
char *muse_music_text(const char *what, size_t *len);

#define MUSE_MUSIC_COVER_PX 240
/* The song's cover into px, room for MUSE_MUSIC_COVER_PX squared. Returns its side, or 0 without one. It
 * takes up to a second or two, on a task of low priority. */
int muse_music_cover(uint16_t *px);
#else
static inline bool muse_music_playing(void) { return false; }
static inline void muse_music_pause(void) {}
static inline bool muse_music_song(char *title, size_t cap) { (void)title; (void)cap; return false; }
static inline int muse_music_read(int16_t *pcm, size_t frames) { (void)pcm; (void)frames; return 0; }
#endif

#ifdef __cplusplus
}
#endif
