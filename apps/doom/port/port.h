/* Between the engine and what runs it: charm/module.c on the charm, host.c on a computer.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t *doom_data;   /* the converted game data, mapped */
void D_DoomMain(void);

/* The picture (video.c). */
void doom_video_next(void);
void doom_video_line(uint16_t *line, int scanline);
bool doom_video_melting(void);   /* the picture changes without a new frame */

/* The buttons and fingers now, on a screen of 480 x 480. True: the game is to save itself and end (input.c). */
typedef struct {
    bool fire, use, menu;   /* menu: only when it is pressed */
    int touches;
    int16_t at[2][2];
} doom_input_t;
bool doom_input(doom_input_t *in);
void doom_end(void) __attribute__((noreturn));

#define AUTOSAVE 5   /* the last of the engine's slots: the game that was left, which opens again */

/* frames of 16-bit stereo sound at 49,716 Hz (sound.c). */
void doom_sound_read(int16_t *pcm, int frames);
/* The engine has time for sound. */
void doom_sound_mix(void);
/* Around what the game changes in it, so never while a mix runs. */
void doom_sound_lock(void);
void doom_sound_unlock(void);
#ifdef __cplusplus
}
#endif
