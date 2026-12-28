/*
 * Muse's characters: the built-in one (muse_pixel.h) and those installed as packages of type "avatar"
 * (muse_apps/muse_apps_character.c, docs/superpowers/specs/2026-12-28-avatar-packages-design.md).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "muse_pixel.h"

/* ---- What a package and the firmware know of each other ---- */

/* The package's section with the signed module. Not a native app's: removing one of those erases the data beside it. */
#define MUSE_CHARACTER_SECTION "gadget.avatar"
#define MUSE_CHARACTER_MAGIC 0x5641544Du   /* "MTAV", in a muse_native_header_t */
/* Raise it with any change to the structs here, to muse_pose_t or to muse_mode_t. */
#define MUSE_CHARACTER_API 1
_Static_assert(sizeof(muse_pose_t) == 24 && MUSE_MODE_COUNT == 7, "packages were built for this pose: raise MUSE_CHARACTER_API");

/* muse_pixel.h's functions. */
typedef struct {
    uint32_t (*accent)(muse_mode_t mode);
    uint32_t (*working_accent)(void);
    void (*render)(const muse_pose_t *pose);
    uint16_t (*cell_rgb565)(int x, int y);
    void (*set_size)(int px);
    void (*scale)(uint16_t *dst, int stride_px, int x0, int x1, int y0, int y1);
    void (*set_background)(uint32_t rgb);
} muse_character_t;

/* The firmware's, so that a package brings no copy. */
typedef struct {
    float (*sin)(float);
    float (*cos)(float);
    float (*exp)(float);
    float (*floor)(float);
    float (*sqrt)(float);
    float (*pow)(float, float);
} muse_character_math_t;

typedef const muse_character_t *(*muse_character_entry_t)(const muse_character_math_t *math);

/* Draws with it from now on, or with the built-in one (NULL). With LVGL's lock held, once the UI has started. */
void muse_ui_set_character(const muse_character_t *character);

/* ---- The choice: absent in a build without apps ---- */

/* Before the UI starts: waits until the chosen one is loaded. */
void muse_character_start(void) __attribute__((weak));
/* The built-in one is 0, then come the installed ones. False past the last. name has MUSE_CHARACTER_NAME_MAX bytes. */
bool muse_character_name(int index, char *name) __attribute__((weak));
int muse_character_shown(void) __attribute__((weak));
void muse_character_select(int index) __attribute__((weak));
/* The chosen one's name, also when it can't be used. False if it's the built-in one or not installed. */
bool muse_character_chosen(char *name) __attribute__((weak));
void muse_character_remove(void) __attribute__((weak));   /* uninstalls it */
