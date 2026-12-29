/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#pragma once

/*
 * Inside the apps component: what the runtime (muse_apps.c) gives the
 * modules that implement the API, one file per group of components/muse_apps/sdk/api/api.json:
 *
 *   muse_apps_sys.c     sys_*, muse_*
 *   muse_apps_ui.c      ui_* (objects, properties, styles, animation, images)
 *   muse_apps_canvas.c  cv_*
 *   muse_apps_chat.c    chat_*
 *   muse_apps_files.c   file_read, state_*
 *   muse_apps_dev.c     dev_*
 *
 * Installed apps (app.install, app.list, app.remove, app.run {id}) live in
 * muse_apps_store.c over muse_apps_catalog.c, and the launcher that opens
 * them, a list of LVGL objects, in muse_apps_launcher.c (the charm's, a grid,
 * in muse_apps_grid.c).
 *
 * Each import is gadget_<name>, declared in muse_apps_api.h (generated from
 * api.json); one a module doesn't define falls back to a weak stub that
 * answers GADGET_ERR_UNSUPPORTED. Imports run on the app's task, one at a
 * time, between the app's instructions: they mustn't block.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "muse_apps_catalog.h"
#include "capabilities_registry.h"
#include "wasm_export.h"

#define MUSE_APPS_NATIVES
#include "muse_apps_api.h"

/* ---- Requests and their answers ---- */

/* Who asked, so the answer goes back there: Muse, the console's "@app" line,
 * the App Store, or nobody (the launcher, the view). */
typedef enum {
    MUSE_APPS_FROM_MUSE, MUSE_APPS_FROM_CONSOLE, MUSE_APPS_FROM_LAUNCHER, MUSE_APPS_FROM_VIEW, MUSE_APPS_FROM_ONLINE
} muse_apps_from_t;
typedef struct {
    muse_apps_from_t from;
    bool from_left;              /* the app slides in from there */
    uint64_t session_generation;  /* MUSE_APPS_FROM_MUSE */
    char request_id[64];
} muse_apps_origin_t;

cJSON *muse_apps_api_command(cJSON *params);

/* Answers a request where it came from. Takes the result. Any task. */
void muse_apps_reply(const muse_apps_origin_t *o, cJSON *result);
cJSON *muse_apps_error(const char *code, const char *message);

/* A custom section of a module's file, or NULL. */
const uint8_t *muse_apps_find_section(const uint8_t *module, size_t len, const char *name, size_t *section_len);

/* An app's manifest (the gadget.manifest section), for installing it: its
 * name, title, icon and colour, each "" if absent, and whether its type is "avatar". False without a manifest. */
bool muse_apps_manifest_info(const uint8_t *bytes, size_t len, char *name, size_t name_cap, char *title,
                             size_t title_cap, char *icon, size_t icon_cap, char *color, size_t color_cap, bool *avatar);

/* ---- The running app ---- */

/* Its name: the manifest's, else its file's, else "console app". */
const char *muse_apps_name(void);
const char *muse_apps_title(void);   /* what the person calls it; the app task only */
/* The manifest lists this permission ("chat.read", "chat.send", "files.home"). */
bool muse_apps_permitted(const char *perm);
/* The API 1.x the running app's manifest asks for: what it knows of (0 without a manifest). */
int muse_apps_api_minor(void);
/* The manifest names this device in requires or uses. */
bool muse_apps_device_allowed(const char *name);

/* An event for on_event, from any task. False if the queue is full and it was
 * dropped (the app is behind). */
bool muse_apps_post(int type, int a, int b);

/* A line in the app's log (app.logs) and the console. */
void muse_apps_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* ---- Operations: calls that finish later with EV_DONE ---- */

/* App task: a new operation id, or GADGET_ERR_LIMIT. buf (in the app's
 * memory, from a WAMR-checked argument; may be NULL) is where its data lands
 * when it finishes, up to cap bytes. */
int32_t muse_apps_op_begin(wasm_exec_env_t env, void *buf, uint32_t cap);
/* Any task, once per operation: result is 0 or more, or a GADGET_ERR_. data
 * (heap_caps memory, or NULL) is the runtime's from here: it copies up to cap
 * bytes of it into the op's buffer on the app task, then frees it, then calls
 * on_event(EV_DONE, op, result). */
void muse_apps_op_finish(int32_t op, int32_t result, void *data, size_t len);

/* ---- Memory: the app's budget (limits.budget_bytes) ---- */

/* PSRAM counted against the budget; NULL past it. */
void *muse_apps_alloc(size_t bytes);
void *muse_apps_calloc(size_t n, size_t size);
void muse_apps_free(void *p);
/* Memory the app holds that the firmware allocates elsewhere (LVGL objects
 * and their styles): false, and nothing counted, past the budget. */
bool muse_apps_charge(size_t bytes);
void muse_apps_uncharge(size_t bytes);
size_t muse_apps_mem_used(void);
size_t muse_apps_mem_budget(void);

/* ---- LVGL ---- */

/* App task: takes LVGL's lock for the rest of the current callback (the
 * runtime gives it back when the callback returns). Call it before touching
 * any LVGL object. */
void muse_apps_ui_lock(void);
/* App task, outside a callback: gives the lock back now. */
void muse_apps_ui_unlock(void);
/* Wakes the app task for its turn (muse_apps_lvgl_turn has work). */
void muse_apps_wake(void);
/* App task: calls one of the app's exports (a trampoline) for an LVGL
 * callback, with a callback's instruction budget; false if it trapped (the app
 * has stopped, where named in its exit). */
bool muse_apps_call_cb(void *fn /* wasm_function_inst_t */, uint32_t argc, uint32_t *argv, const char *where);

/* ---- Timers and frames (muse_apps.c) ---- */

int32_t muse_apps_timer_set(int32_t id, int32_t ms, bool repeat);
int32_t muse_apps_timer_stop(int32_t id);
int32_t muse_apps_frame_rate(int32_t fps);
void muse_apps_keep_awake(int on);   /* 2: fully lit */
void muse_apps_ambient(bool on);
void muse_apps_exit(void);

/* ---- Module hooks: the runtime calls them on the app task ---- */

/* At start, beside the gadget module: registers LVGL's own functions as the
 * "lvgl" module (muse_apps_lvgl.c). False if WAMR wouldn't take them. */
bool muse_apps_lvgl_register(void);
/* The module loaded (its bytes are still there): which function table slots
 * hold LVGL's functions (muse_apps_lvgl.c). */
void muse_apps_lvgl_scan(const uint8_t *bytes, size_t len);
/* The app instantiated, before _initialize and on_start. */
struct WASMModuleInstanceCommon;     /* wasm_module_inst_t */
void muse_apps_lvgl_start(struct WASMModuleInstanceCommon *inst);
/* The app's turn: LVGL's callbacks waiting for it. False if one trapped. */
bool muse_apps_lvgl_turn(void);
/* lvgl.capabilities.json, as app.api serves it: the LVGL release, the
 * functions served (name: WAMR signature), LVGL's public headers (path: the
 * start of its SHA-256) and the app's side (files: name: text). Written to
 * out up to cap bytes (NUL-ended when it fits); its length either way. */
typedef struct {
    const char *name, *text;
} muse_apps_lvgl_file_t;
size_t muse_apps_lvgl_doc(char *out, size_t cap, const muse_apps_lvgl_file_t *files, int n_files);
/* The app kit (sdk/), in pack_kit.py's order. */
enum { MUSE_APPS_KIT_API, MUSE_APPS_KIT_LVGL, MUSE_APPS_KIT_FILES = MUSE_APPS_KIT_LVGL + 4 };
/* Unpacks it: a block for the caller to heap_caps_free(), or NULL without the memory. */
char *muse_apps_kit_open(const char *files[MUSE_APPS_KIT_FILES]);
/* The LVGL release the module serves, and how many functions. */
const char *muse_apps_lvgl_version(void);
int muse_apps_lvgl_count(void);
/* Frees what muse_apps_lvgl.c holds for the app (muse_apps_ui_priv.h). */
struct _lv_obj_t;
void muse_apps_lvgl_release(struct _lv_obj_t *root);

/* The app starts (its view is open, no callback has run yet). */
void muse_apps_ui_start(void);
void muse_apps_chat_start(void);
void muse_apps_dev_start(void);
/* The app has stopped (no more callbacks; LVGL's lock not held; the view
 * still open). Free what the app held. */
void muse_apps_ui_stop(void);
void muse_apps_canvas_stop(void);
void muse_apps_chat_stop(void);
void muse_apps_files_stop(void);
void muse_apps_dev_stop(void);
void muse_apps_sys_stop(void);

/* What Muse is doing, as GADGET_MUSE_*. */
int muse_apps_muse_mode(void);
/* Pixels to keep clear of the edges (INFO_SAFE_INSET). */
int muse_apps_safe_inset(void);
/* A device's description as JSON, as device.guide and dev_describe give it. */
cJSON *muse_apps_describe_device(const capability_t *dev);

/* ---- Installed apps (muse_apps_store.c, over muse_apps_catalog.c) ---- */

/* Mounts the "apps" partition and starts the store's task. Once, at boot. */
void muse_apps_store_start(void);
/* A copy of the installed apps, in the owner's order. Any task. */
int muse_apps_store_list(muse_apps_entry_t *out, int max);
/* An installed avatar, from 0. False past the last. Any task. */
bool muse_apps_store_avatar(int index, muse_apps_entry_t *out);
/* Moves whenever that list changes. */
unsigned muse_apps_store_revision(void);
/* The installed app id; false if there's none. */
bool muse_apps_store_find(const char *id, muse_apps_entry_t *out);
/* app.list's result. */
cJSON *muse_apps_store_list_result(void);
/* Work for the store's task, answered through muse_apps_reply (app.run's
 * through the app that runs). False if its queue is full. id may be NULL or
 * "" for an install: the manifest's name; name, icon and colour likewise
 * default to the manifest's title, icon and colour. path is a .wasm file or
 * an app's folder holding app.wasm. */
bool muse_apps_store_install(const muse_apps_origin_t *o, const char *id, const char *name, const char *icon,
                             const char *color, const char *path, const char *sha256);
/* The console's upload instead of a file on the VM; takes bytes if it returns true. */
bool muse_apps_store_install_bytes(const muse_apps_origin_t *o, const char *id, const char *name, const char *icon,
                                   const char *color, uint8_t *bytes, size_t len);
bool muse_apps_store_remove(const muse_apps_origin_t *o, const char *id);
/* To place to of the list, from 0. Until every move is done, moving says so and the list may still have the old order.
 * Then the revision has moved, and failed says, once, that one couldn't be saved. */
bool muse_apps_store_move(const char *id, int to);
bool muse_apps_store_moving(void);
const char *muse_apps_store_failure(void);   /* once: what the launcher asked for and didn't get, or NULL */
/* The App Store's requests (muse_apps_online.c), answered through muse_apps_online_done(). */
bool muse_apps_store_online_list(void);
bool muse_apps_store_online_install(const muse_apps_entry_t *app);
/* file_read("/usage"), which finishes op (muse_apps_online_usage()). */
bool muse_apps_store_online_usage(int32_t op);
bool muse_apps_store_open(const muse_apps_origin_t *o, const char *id);
/* The store's task then calls muse_apps_character_load(), and notifies the task that waits, if any. */
bool muse_apps_store_load_character(void *waits /* TaskHandle_t */);
/* The gadget was unpaired: every app goes, before anything else is installed. */
bool muse_apps_store_forget_all(bool *no_room);

/* The gadget's own files ("files" partition, muse_apps_flash.c): Muse's
 * files.put, files.list and files.remove, answered through muse_apps_reply.
 * name is a file's name in the partition, without the leading '/'; sha256,
 * if given, must be the file's. False if the queue is full. */
bool muse_apps_store_file_put(const muse_apps_origin_t *o, const char *path, const char *name, const char *sha256);
/* The console's upload; takes bytes if it returns true. */
bool muse_apps_store_file_put_bytes(const muse_apps_origin_t *o, const char *name, uint8_t *bytes, size_t len);
bool muse_apps_store_file_remove(const muse_apps_origin_t *o, const char *name);
bool muse_apps_store_file_list(const muse_apps_origin_t *o);
/* Apps' reads, on a reader task of the store's (flash reads need a stack the
 * caches being off can't reach, on boards without XIP from PSRAM): finishes
 * op with the bytes, as file_read's EV_DONE; false if its queue is full. */
bool muse_apps_store_file_read(const char *name, size_t offset, size_t max, int32_t op);
/* The whole file, up to max bytes, blocking the caller (an image loader's
 * thread): 0 with *out (the caller frees it), or a GADGET_ERR_. */
int32_t muse_apps_store_file_load(const char *name, size_t max, uint8_t **out, size_t *len);

/* From the store's task, to the runtime: run an installed app's module
 * (takes bytes), or say why it couldn't be read. */
void muse_apps_run_installed(const muse_apps_origin_t *o, const char *id, const char *name, uint8_t *bytes,
                             size_t len);
void muse_apps_open_failed(const muse_apps_origin_t *o, const char *code, const char *message);
/* Closes the running app if it's installed app id (NULL, for unpairing: any app).
 * Any task but the app task. */
void muse_apps_stop_installed(const char *id);

/* ---- Avatars (muse_apps_character.c, muse_character.h) ---- */

#if CONFIG_MUSE_NATIVE_APPS
/* On the store's task: shows the chosen one if it's installed, else the built-in one. False if its package couldn't be
 * read, which may have taken it off the catalog. */
bool muse_apps_character_load(void);
/* An avatar was installed: the chosen one can show again after a crash (muse_character_start). */
void muse_apps_character_installed(void);
#else
static inline bool muse_apps_character_load(void) { return true; }
static inline void muse_apps_character_installed(void) {}
#endif

/* ---- The launcher (muse_apps_launcher.c, or muse_apps_grid.c with CONFIG_MUSE_APPS_NAV), on the app task ---- */

/* Builds it under the view's root (just opened), which it goes with; back: from an app, not opened afresh.
 * False without memory. */
bool muse_apps_launcher_show(bool back);
void muse_apps_launcher_event(int type, int a, int b);
/* A few times a second: the list as the store has it, and notes running out. */
void muse_apps_launcher_frame(uint32_t now_ms);
/* Its Close row (or Esc): back to the face, as the power key does. In muse_apps.c. */
void muse_apps_launcher_close(void);
/* Opens Settings or its Activity page, one of the grid's own screens (MUSE_SCREEN_), over what shows. False: screen is
 * neither. With LVGL's lock held. */
bool muse_apps_open_settings(const char *screen);
/* What the grid shares with the App Store. The events: a is 1 to remove, 0 to keep; a tap (muse_apps_online_ui.c). The
 * parts, with LVGL's lock held: a black screen over the view's root, an app's icon on its disc, and the question
 * before removing an app. */
enum { MUSE_APPS_EV_ANSWER = 102, MUSE_APPS_EV_ONLINE };
struct _lv_obj_t *muse_apps_screen(struct _lv_obj_t *root);
void muse_apps_disc(struct _lv_obj_t *parent, int size, const muse_apps_entry_t *app);
void muse_apps_ask_remove(struct _lv_obj_t *parent, const char *app);

/* ---- The App Store (muse_apps_online_ui.c), on the app task with LVGL's lock held ---- */

/* It takes the launcher's place on the view's root, and gives it back when swiped away. */
void muse_apps_online_ui_show(struct _lv_obj_t *root);
/* An app was closed (back) or the launcher opened: true if the App Store took the root instead, to show the page that
 * app was opened from. */
bool muse_apps_online_ui_return(struct _lv_obj_t *root, bool back);
/* The launcher is about to open. store: as the App Store, from Home, where going back from it then leads. */
void muse_apps_online_ui_from_home(bool store, bool from_left);
bool muse_apps_online_ui_shown(void);
/* Registers the "usage" device, whose action asks for Clawdmeter's computer. */
void muse_apps_online_ui_init(void);
void muse_apps_online_ui_event(int type, int a, int b);
void muse_apps_online_ui_open_failed(const char *text);
/* On the page of the app it is about, now or once that is back. */
void muse_apps_online_ui_note(const char *text);
void muse_apps_online_ui_frame(void);

/* A line at the bottom for a few seconds: "Pomodoro stopped". */
void muse_apps_launcher_note(const char *text);
/* The app opened there won't: says why. */
void muse_apps_launcher_open_failed(const char *text);

/* ---- Muse's VM, over Link's session (muse_apps_vm.c) ---- */

/* Whole files, for app.run and the console: block the calling task. On
 * success the caller owns *out. False with a message in err. */
bool muse_apps_vm_file_read(const char *path, size_t max_bytes, int timeout_ms, uint8_t **out, size_t *len,
                            char *err, size_t err_len);
bool muse_apps_vm_file_write(const char *path, const uint8_t *data, size_t len, int timeout_ms, char *err,
                             size_t err_len);
/* The same read handed to sink a piece at a time (up to a frame's worth), for
 * files too large to hold whole; sink returning false stops it. *len is what
 * sink took. */
bool muse_apps_vm_file_stream(const char *path, size_t max_bytes, int timeout_ms,
                              bool (*sink)(void *ctx, const uint8_t *data, size_t len), void *ctx, size_t *len,
                              char *err, size_t err_len);
/* Cancels whatever requests the app left open. */
void muse_apps_vm_close_all(void);
/* An app's path, as file_read and ui_image_load take it, as a path on the VM
 * relative to home: relative to the app's folder, or from "~/" with the
 * files.home permission. 0, or GADGET_ERR_ARG (absolute, "..", too long),
 * GADGET_ERR_DENIED, or GADGET_ERR_UNSUPPORTED (a console app has no folder). */
int32_t muse_apps_vm_path(const char *path, char *out, size_t cap);
/* A path from "/" (file_read, ui_image_load) as the gadget's own file's name
 * in the "files" partition: 0, or ERR_ARG for a bad name, ERR_DENIED without
 * the files.gadget permission. */
int32_t muse_apps_gadget_path(const char *path, char *name, size_t cap);
/* The gadget's folder on the VM: "workspace/gadgets/devices/<gadget>". */
const char *muse_apps_device_dir(void);
