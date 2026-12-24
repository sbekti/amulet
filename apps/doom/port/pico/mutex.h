/* The music's own locks. doom_sound_lock (port.h) keeps the game out of it while it plays, so they exclude nothing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "pico.h"
typedef struct { int unused; } mutex_t;
static inline void mutex_init(mutex_t *m) { (void)m; }
static inline void mutex_enter_blocking(mutex_t *m) { (void)m; }
static inline void mutex_exit(mutex_t *m) { (void)m; }
