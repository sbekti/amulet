/*
 * What a native app and the firmware know of each other (docs/superpowers/specs/2026-12-22-doom-design.md). The app's
 * file is a WebAssembly module without code: its manifest, and this module in a custom section, "gadget.native". The
 * firmware checks the signature, loads the module into one block of PSRAM and calls its entry with the table below.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MUSE_NATIVE_MAGIC 0x54414E4Du   /* "MNAT" */
#define MUSE_NATIVE_API 1

/* The section: this header, `image` bytes, then `relocs` 32-bit offsets of the words that take the load address. As a
 * signed firmware image, it is padded to 4 KB, and its signature is the 4 KB after it. */
typedef struct {
    uint32_t magic, api;
    uint32_t image;       /* code, constants and data */
    uint32_t zero;        /* zeroed memory after them */
    uint32_t entry;       /* offset of the entry function */
    uint32_t relocs;
    uint32_t link_base;   /* the offset both address ranges were linked at */
    uint32_t data;        /* bytes of data the app needs in flash, the file data_sha256.data beside the App Store's apps */
    char data_sha256[68];   /* in hex, NUL-ended */
} muse_native_header_t;

typedef void (*muse_native_fill_t)(uint8_t *dst, int stride, int row, int rows, void *arg);

typedef struct {
    uint32_t api;
    void (*log)(const char *line);
    int (*format)(char *out, size_t cap, const char *format, va_list args);
    int64_t (*time_us)(void);
    void (*sleep_ms)(uint32_t ms);
    unsigned (*core)(void);

    void *(*alloc)(size_t bytes, bool internal);
    void (*free)(void *memory);

    /* Counting semaphores and tasks. A task ends by returning. */
    void *(*sem_new)(int max, int count);
    bool (*sem_take)(void *sem, uint32_t ms);
    bool (*sem_give)(void *sem);
    int (*sem_count)(void *sem);
    bool (*task)(void (*run)(void *arg), void *arg, const char *name, uint32_t stack, int core, int priority);
    void *(*self)(void);   /* the task that asks */

    /* The app's data in flash, mapped, and after its data_bytes (whole sectors) the room for what it saves. Read them
     * only between flash_enter and flash_leave: nothing writes flash in between. */
    const uint8_t *data;
    size_t data_bytes;
    void (*flash_enter)(void);
    void (*flash_leave)(void);
    /* Erases the sectors from `at` that take the bytes and writes them, the first 16 last: a write cut short leaves
     * 0xFF there. Not between flash_enter and flash_leave. */
    bool (*data_write)(size_t at, const void *bytes, size_t len);

    /* The screen stays upright, the buttons on its top edge. Draws a rectangle, filled a few rows at a time in the panel's byte order. Returns once it is sent. */
    void (*draw)(int x1, int y1, int x2, int y2, int rows, muse_native_fill_t fill, void *arg);
    /* One line of text in the charm's font, 26 px or for a note 24, added to a picture of `stride` x `rows`, 0 to 255.
     * Returns its width. */
    int (*text)(const char *text, bool note, uint8_t *gray, int stride, int rows);
    /* The buttons held now: bit 0 the right one, bit 1 the left one. Bit 2: the middle one was
     * pressed since the last call. Holding that one ends the app. */
    unsigned (*buttons)(void);
    int (*touches)(int16_t at[2][2]);   /* where the fingers are, up to two */
    /* From now on the firmware's sound task calls read for the next frames of 16 kHz mono. NULL: no more, and no call
     * still runs when it returns. */
    void (*sound)(void (*read)(int16_t *pcm, size_t frames));
    bool (*stopping)(void);   /* the person or the charm wants the app gone: it has 3 s */
} muse_native_host_t;

typedef int (*muse_native_entry_t)(const muse_native_host_t *host);
