/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
/* Held for a few instructions, between the two drawing tasks, which run on different cores. On the charm it must be in
 * internal RAM: the ESP32-S3 has no atomic instructions for PSRAM, where the rest of the module is. */
typedef volatile uint8_t spin_lock_t;
#define spin_lock_instance(number) doom_draw_lock
extern uint8_t *doom_draw_lock;
static inline uint32_t spin_lock_blocking(spin_lock_t *lock)
{
    while (__atomic_test_and_set(lock, __ATOMIC_ACQUIRE)) {}
    return 0;
}
static inline void spin_unlock(spin_lock_t *lock, uint32_t unused) { (void)unused; __atomic_clear(lock, __ATOMIC_RELEASE); }
