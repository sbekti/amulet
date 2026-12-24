/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "pico.h"
typedef struct { uint8_t *bytes; size_t size; } mem_buffer_t;
struct audio_buffer {
    mem_buffer_t *buffer;
    uint32_t sample_count, max_sample_count;
};
typedef struct audio_buffer audio_buffer_t;
