#pragma once

/*
 * The App Store's list and downloads (muse_apps_online.c), for
 * CONFIG_MUSE_APPS_ONLINE. The app task asks, the store's task
 * (muse_apps_store.c) does the work, and the list exists only while the store
 * is open or a request runs.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "muse_apps_catalog.h"

typedef enum {
    MUSE_APPS_ONLINE_OK,
    MUSE_APPS_ONLINE_NO_WIFI,
    MUSE_APPS_ONLINE_NO_ANSWER,     /* no server, or none this network reaches */
    MUSE_APPS_ONLINE_UNAVAILABLE,   /* it answered, without what was asked for */
    MUSE_APPS_ONLINE_INTERRUPTED,
    MUSE_APPS_ONLINE_DAMAGED,       /* not the bytes the list promises */
    MUSE_APPS_ONLINE_CHANGED,       /* the list's version of the app is gone */
    MUSE_APPS_ONLINE_BUSY,          /* too little memory, or too many requests */
    MUSE_APPS_ONLINE_NO_SPACE,
    MUSE_APPS_ONLINE_TOO_MANY,
    MUSE_APPS_ONLINE_NOT_SAVED,
    MUSE_APPS_ONLINE_FAILED,        /* anything else: the installer refused the app */
} muse_apps_online_result_t;

/* ---- The app task ---- */

/* Loads the list, unless a request from before the App Store was closed still runs: true, and an install's list is
 * still there. */
bool muse_apps_online_open(void);
void muse_apps_online_reload(void);
/* Installs or updates an app of the list. */
void muse_apps_online_install(const muse_apps_online_t *app);
/* A request runs: the list and the last result aren't there to read. An install leaves the list readable. */
bool muse_apps_online_busy(void);
muse_apps_online_result_t muse_apps_online_result(void);
/* NULL before it loads and when it couldn't. */
const muse_apps_online_t *muse_apps_online_list(int *count);
/* Frees the list, now or when the request that runs is done. */
void muse_apps_online_close(void);

/* ---- The store's task ---- */

/* Each returns NULL, or an error code as muse_apps_catalog_install() does. */
const char *muse_apps_online_load(void);
/* The module, of exactly bytes; the caller frees *out. */
const char *muse_apps_online_fetch_app(const char *sha256, size_t bytes, uint8_t **out);
/* A file of exactly bytes, 4 KB at a time (the last filled up with 0xFF), until take returns false. */
const char *muse_apps_online_fetch_sectors(const char *file, size_t bytes, bool (*take)(void *ctx, size_t at, const uint8_t *sector),
                                           void *ctx);
/* file_read("/usage"), for the operation: GADGET_ERR_NOT_FOUND without a server, GADGET_ERR_OFFLINE without Wi-Fi. */
void muse_apps_online_usage(int32_t op);
/* The request is done: its error code, or NULL. */
void muse_apps_online_done(const char *code);
