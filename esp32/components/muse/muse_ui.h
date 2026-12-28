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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "muse_charm_move.h"
#include "sdkconfig.h"

/*
 * Bring up the display and build the UI: the avatar on the main tile,
 * settings one swipe left, and optional Latest reply one swipe right. Also owns screen sleep and brightness.
 */
esp_err_t muse_ui_start(void);
/* What's on screen, for the bench: "face", "settings", "settings/sleep",
 * "menu", "image". Under the display lock. */
void muse_ui_page_name(char *buf, size_t n);

/* From any task: the screen has gone dark for sleep (and not yet woken). */
bool muse_ui_dark(void);
/* The microphone's glow for a picture drawn while LVGL is held (a native app's), before each one. */
void muse_ui_glow_held(void);
/* What the screen shows, for apps (EV_SCREEN's values): dark, lit, or the always-on dim state. */
enum { MUSE_UI_SCREEN_DARK = 0, MUSE_UI_SCREEN_LIT = 1, MUSE_UI_SCREEN_DIM = 2 };
int muse_ui_screen(void);

#if CONFIG_MUSE_BENCH_IMAGE
/* Bench: frames drawn since the last call, as @fps {"frames","fps","worst_gap_ms","frame_ms","max_ms",
 * "wait_ms","kpx"}: the rate and the longest gap between frames while things moved (gaps over 100 ms
 * are stillness, left out); each frame's average and longest time from refresh start to its last band
 * handed to the panel, the average part of it LVGL waited for the panel, and the average thousands of
 * pixels it sent. For redraws of half the panel or more after a press, large_fps and large_gap_ms
 * count all gaps within a gesture. last_large_ms is from the latest press to the last such handoff.
 * Then starts over. */
void muse_ui_fps_report(void);
/* A frame of px pixels sent to the panel without LVGL, from its start to its end. */
void muse_ui_fps_begin(void);
void muse_ui_fps_end(int32_t px);
/* Pixels sent without LVGL in one of its own frames. */
void muse_ui_fps_add(int32_t px);
#else
static inline void muse_ui_fps_begin(void) {}
static inline void muse_ui_fps_end(int32_t px) { (void)px; }
static inline void muse_ui_fps_add(int32_t px) { (void)px; }
#endif
#if CONFIG_MUSE_AMBIENT
/* Bench (console "ambient"): @ambient {"screen":"lit|dim|dark","look":"none|app|clock|home",
 * "walk":[dx,dy],"brightness":N,"min":N}. */
void muse_ui_ambient_status(void);
#endif

/* From any task: the brightness a running app asks for, 1 to 100, or 0 for
 * the person's own setting again. */
void muse_ui_app_brightness(int pct);

/* From any task: the face tile is the currently visible tile. */
bool muse_ui_face_active(void);
/* From any task: a vertical volume drag owns the current touch (no hold PTT). */
bool muse_ui_volume_swiping(void);
/* From any task, without waiting: the next frame shows the vertical volume
 * indicator for a board's own volume control (a rotary crown). */
void muse_ui_show_volume_hint(int volume);
/* An app's volume button: Speaker's volume card (muse_home.h), over the app. Any task. */
void muse_ui_show_volume(void);
/* An app gives way to the keyboard, which comes back to it: a new name for a file on the card. done gets it on LVGL's task, unless
 * the person goes back. Not from LVGL's task. */
void muse_ui_ask_name(const char *app, const char *title, const char *name, int max_len, void (*done)(const char *name));
/* When the next alarm rings, as the clock shows it. False: none within a day. */
bool muse_ui_next_alarm(char *out, size_t n);
/* The charm's alert that an app's time is over still rings. Any task. */
bool muse_ui_ringing(void);

#if CONFIG_MUSE_CHARM_UI && CONFIG_MUSE_BOARD_WAVESHARE_S3_216
bool muse_ui_has_drawn(void);
/* The battery fell to 15 % on battery (low), or no longer is: wakes the screen for an alert. Any task. */
void muse_ui_low_battery(bool low);
/* USB was plugged in: shows the battery's level for a moment. Any task. */
void muse_ui_plugged_in(void);
/* What a button does (MUSE_CHARM_DO_* of muse_charm_buttons.h) that the screen decides: Back, Home, an alert's
 * dismissal, a pairing code's answer. Any task. */
void muse_ui_button(unsigned does);
/* The pairing or update card is up. Any task. */
bool muse_ui_prompt_shown(void);
/* The power menu, Restart and Power Off: while the middle button is held and after, or as Quick Settings opens it. */
void muse_ui_power_menu_hold(bool held);
void muse_ui_power_menu_show(void);
void muse_ui_power_menu_close(void);
bool muse_ui_power_menu_open(void);
#endif

/* The face has the v1.0 home's screen hold region:
 * set once the UI is up, then constant. */
bool muse_ui_has_hold_region(void);
/* The touch now down (or the last one, until the next touch-down) is a
 * swipe: it moved past the slop from where it went down, or a page or list
 * started scrolling with it (muse_swipe.h). The control under its start
 * gets no tap or hold: LVGL's clicks and long presses are stopped here, and
 * the controls that time their own holds (the home's Call button and hold
 * region) ask this. LVGL task. */
bool muse_ui_touch_swiped(void);

/* Bench and renderer: shows "face", "status", "settings" or
 * "settings/<page>" ("sound", "display", "talk", "about"...). LVGL task. */
void muse_ui_goto(const char *page);
/* From any task: runs fn(arg) on the LVGL task at its next frame (bench
 * presses that read LVGL's objects). False: one is already waiting, or arg
 * is longer than 47 bytes. */
bool muse_ui_run_in_lvgl(void (*fn)(const char *arg), const char *arg);

/* The functions below run in the LVGL task (or with the display lock held). */

/* Slide back to the face (e.g. when a talk starts). */
void muse_ui_show_face(void);
/* An app or the apps list went: the face, unless a panel covers it, slides in. */
void muse_ui_uncovered(muse_charm_move_t move);
/* Settings and Quick Settings go. */
void muse_ui_close_panels(muse_charm_move_t move);
/* Settings or Quick Settings shows, over an app too. Any task. */
bool muse_ui_panel_shown(void);
#if CONFIG_MUSE_CHARM_UI
/* Settings, over what shows (from Quick Settings' gear, or the apps for Activity). LVGL task.
 * muse_ui_show_face() closes it. */
void muse_ui_open_settings(void);
#endif
/* The passcode keypad came up or went (its own module, LVGL's task): a touch already down then presses nothing on
 * what's shown now, and one that goes down after does (the frame's own check would come a frame late). */
void muse_ui_cards_changed(void);
/* Settings sub-pages turn off the tile swipe so they can use horizontal gestures. */
void muse_ui_set_swipe_enabled(bool enabled);
/* Temporarily applies a brightness while a slider is dragged; < 0 ends the preview without writing the panel (the
 * screen's own level returns with its next lit frame, so a dark screen stays dark). */
void muse_ui_preview_brightness(int pct);
/* Whether this screen's replies follow the Text size setting: a bigger
 * screen's reading page, or a small one's full-screen reply. */
bool muse_ui_text_size_applies(void);

/*
 * display.draw_url, from any task. An image covers the face until a tap, a
 * talk, the menu or muse_ui_image_hide(). Pixels are RGB565, high byte first.
 * The size is false without PSRAM for the image. Before the UI is up, the
 * LVGL UI already gives the board's size, so display.* can be listed early;
 * draws fail until the UI starts.
 */
bool muse_ui_image_size(int *w, int *h);
/* The panel is round: the image's corners are cut off. */
bool muse_ui_image_round(void);
/* What the panel shows of those pixels: 16 (colour), or 2 on a four-gray e-paper. */
int muse_ui_image_bits(void);
/* The image is complete: a four-gray e-paper dithers it to its grays. */
void muse_ui_image_done(void);
bool muse_ui_image_draw(int x, int y, int w, int h, const uint16_t *pixels);
void muse_ui_image_hide(void);
/* From any task: hide the image ms from now (display.show_image's showing),
 * from the frame tick; 0 or less cancels a pending hide. A new image's first
 * rectangle or any hide cancels it too. Logged on mg.image. */
void muse_ui_image_hide_after(int ms);
/*
 * The avatar face (main/mg_face.h), from any task: px is a full-panel
 * RGB565 picture (native order, heap_caps_malloc'd, the scrim already baked
 * in) that the home draws under everything else on its face in place of
 * Pixel Muse; muse_ui takes it and frees it when it's replaced. NULL brings
 * Pixel Muse back. Applied on the next frame; turns and the turn dot
 * and every control work as on the plain face.
 */
void muse_ui_face_bg_set(uint16_t *px);
/* The avatar's plain picture (the JPEG decoded at the panel's size: no Size,
 * no scrim), handed over like muse_ui_face_bg_set's (takes px, NULL for none;
 * any task). The calling screen shows it at 40 % behind
 * "Calling…" while the avatar face is picked and stored. */
void muse_ui_face_plain_set(uint16_t *px);
/* That picture for LVGL (an lv_image_dsc_t *), NULL with none; *ver changes
 * whenever it does: set the image's source again then (LVGL task only). */
const void *muse_ui_face_image(uint32_t *ver);
/* Watcher camera mode: shows an on-screen shutter hint over the live image. */
void muse_ui_camera_hint(bool visible);

#if CONFIG_MUSE_BOARD_WXM_WG1200
/* Notification overlay card (wg1200.notify), callable from any task.
 * Wakes the screen, shows title + wrapped message + "Tap to dismiss" footer,
 * and auto-dismisses after duration_s seconds (0 = stay until tapped). */
bool muse_ui_notify_show(const char *title, const char *message, int duration_s);
void muse_ui_notify_hide(void);
#endif

/* Bench testing, from any task: streams the screen over USB serial. */
void muse_ui_request_snapshot(void);
#if CONFIG_MUSE_CHARM_UI
/* The screen as the glass shows it, RGB565, for lv_draw_buf_destroy(). NULL: no memory, a private page, or LVGL
 * is stopped. Any task. */
struct _lv_draw_buf_t *muse_ui_capture(void);
#endif
/* The update card asks for its confirm press and is on show (muse_local_press_set_shown). Any task. */
bool muse_ui_update_prompt_shown(void);
/* A card that asks for a press or a code is up: pairing, an update, or the passcode keypad. Any task. */
bool muse_ui_card_shown(void);
/* The Settings > Display > Rotation row the screen runs: the saved one once the board applied it at boot, else 0. */
int muse_ui_rotation(void);
#if CONFIG_MUSE_AUTO_ROTATE
/* Turns the screen now (LVGL's task, the display lock held): the board's set_rotation, then a full redraw. False if
 * the board refused it (the screen stays as it was). */
bool muse_ui_set_rotation_live(int quarter_turns);
/* Any task: auto-rotate's next turn, applied on LVGL's task while the screen is on. */
void muse_ui_request_turn(int quarter_turns);
#endif
#if CONFIG_LV_USE_SNAPSHOT
/* Bench-only, from any task: select the touch tile without pretending a/s
 * are touch-menu navigation. No effect on non-touch boards. */
void muse_ui_bench_page(bool settings);
/* Display-only demo name for privacy-safe screenshots; no provisioning changes. */
void muse_ui_bench_demo(bool enabled);
#endif

/* Bench (console ui.redraw=N): N timed full redraws of the screen on show (min, average, max microseconds).
 * On the LVGL task only (muse_ui_run_in_lvgl). */
void muse_ui_redraw_cost(int n, uint32_t *min_us, uint32_t *avg_us, uint32_t *max_us);
