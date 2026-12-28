/*
 * Native apps (include/muse_native_api.h): machine code with the firmware's signature, alone on the screen while it runs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Once, at boot. */
void muse_native_start(void);

/* The native module in an app's file, or NULL. */
const uint8_t *muse_native_find(const uint8_t *app, size_t len, size_t *module_len);

/* Runs the module of an app that has the view open, on the app's task, and frees `app`. It first downloads the data
 * that the module needs. stopping: the app is to end. Returns NULL, or what went wrong, in words for the person. */
const char *muse_native_run(uint8_t *app, size_t len, const char *title, bool (*stopping)(void));

/* On a task with a stack in any memory: a signed module that isn't an app, made ready to call. NULL, or its memory for
 * heap_caps_free(). It keeps nothing of `package`, which it changes. */
void *muse_native_load(uint8_t *package, size_t len, const char *section, uint32_t magic, uint32_t api, void **entry);

/* A button of the app's view (muse_app_view.h). Any task. */
void muse_native_button(int button, bool down);
