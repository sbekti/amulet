/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "pico.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    void *handle;
    volatile int permits;
    int max;
} semaphore_t;
void sem_init(semaphore_t *sem, int permits, int max);
int sem_available(semaphore_t *sem);
bool sem_release(semaphore_t *sem);
void sem_acquire_blocking(semaphore_t *sem);
bool sem_acquire_timeout_ms(semaphore_t *sem, uint32_t ms);
#ifdef __cplusplus
}
#endif
