/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "pico.h"
#define PICO_SCANVIDEO_PIXEL_FROM_RGB8(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3))
