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
#include <stdint.h>

#include "lvgl.h"
#include "muse_charm_move.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The screen an app runs on (CONFIG_MUSE_APP_VIEW; WebAssembly apps run in
 * components/muse_apps). While it's open, a full-screen root object covers
 * the Muse UI (the pairing card stays above it), the app builds its LVGL
 * objects under the root, and it gets touch, gestures and the buttons by
 * role. The power key (or the exit button held 2 s), a voice call or the video
 * view closes it.
 */

/* What the app gets (the apps runtime checks these match components/muse_apps/sdk/api's EV_ and
 * BUTTON_ values). */
enum {
    MUSE_APP_EV_BUTTON = 2,     /* a = MUSE_APP_BUTTON_*, b = MUSE_APP_BTN_* */
    MUSE_APP_EV_TOUCH_DOWN = 4, /* a = x, b = y: a touch on the root, not on a clickable object */
    MUSE_APP_EV_TOUCH_MOVE = 5,
    MUSE_APP_EV_TOUCH_UP = 6,
    MUSE_APP_EV_GESTURE = 7,    /* a = MUSE_APP_GESTURE_* */
};
enum {
    MUSE_APP_BUTTON_PRIMARY = 1, /* the talk button */
    MUSE_APP_BUTTON_SECONDARY,   /* the speaker or aux button */
    MUSE_APP_BUTTON_UP,
    MUSE_APP_BUTTON_DOWN,
    MUSE_APP_BUTTON_LEFT,
    MUSE_APP_BUTTON_RIGHT,
    MUSE_APP_BUTTON_ENTER,
    MUSE_APP_BUTTON_BACK,
};
enum { MUSE_APP_BTN_DOWN = 1, MUSE_APP_BTN_UP, MUSE_APP_BTN_LONG };
enum { MUSE_APP_GESTURE_LEFT = 1, MUSE_APP_GESTURE_RIGHT, MUSE_APP_GESTURE_UP, MUSE_APP_GESTURE_DOWN };
/* Why the view asks the app to close. */
enum { MUSE_APP_STOP_USER = 1, MUSE_APP_STOP_CALL = 3, MUSE_APP_STOP_VIDEO = 4, MUSE_APP_STOP_UPDATE = 6 };

typedef struct {
    /* Touch and gestures (LVGL's task), buttons (the input task or a timer):
     * copy and return. */
    void (*input)(int type, int a, int b);
    /* Close the app: the power key or the exit hold, or a call or video starting (any task). */
    void (*exit)(int reason);
} muse_app_view_cbs_t;

/* From the app's task, without LVGL's lock: open creates the root (false
 * before the UI is up), close deletes it and everything under it. */
bool muse_app_view_open(const muse_app_view_cbs_t *cbs);
void muse_app_view_close(void);
/* Takes it off the screen now (any task), ahead of a close from the
 * app's task: what shows next draws once, and the close then redraws nothing. */
void muse_app_view_hide(void);
/* An app has drawn its screen, or a panel over it goes: it slides in (muse_charm_slide_in). False if it isn't on show. */
bool muse_app_view_enter(muse_charm_move_t move);
bool muse_app_view_is_open(void);

/* LVGL's lock, for building under the root from the app's task. */
void muse_app_view_lock(void);
void muse_app_view_unlock(void);
/* A full-screen label under an app, for a radio mode's wait. */
void muse_app_view_cover(const char *text);
/* The root, with the lock held; NULL while closed. */
lv_obj_t *muse_app_view_root(void);

/* Whether an app (not the apps list) runs on the view, and what it asked of the screen
 * (sys_ambient, sys_keep_awake), for the screen's timeout (muse_ambient_core.h). All off
 * whenever the view opens or closes. Any task. */
void muse_app_view_set_app(bool running, bool ambient, bool keep_awake);
bool muse_app_view_app_running(void);
bool muse_app_view_ambient(void);
bool muse_app_view_keep_awake(void);
/* While a game plays (sys_game_controls): a hold of the talk button and a swipe up from the bottom edge are the app's.
 * Off once the app stops. Any task. */
void muse_app_view_set_game_controls(bool on);
bool muse_app_view_game_controls(void);

/* The app that stopped last, for the Activity Monitor: its title and the most memory it took, from the app's task
 * without LVGL's lock. The title is NULL until one has; read it with the lock held. */
void muse_app_view_set_last(const char *title, size_t peak);
const char *muse_app_view_last(size_t *peak);
/* The apps' flash, for it too, whenever an app is installed or removed. Both 0 until known. Any task. */
void muse_app_view_set_storage(size_t used, size_t total);
void muse_app_view_storage(size_t *used, size_t *total);

/* While on, the talk key records for Muse rather than going to the app. */
void muse_app_view_talk_to_muse(bool on);
/* A game's: until the view closes, no hold of a button does anything else, and none sounds. The middle one is the game's
 * too, as MUSE_APP_BUTTON_ENTER (muse_app_view_middle): held, it goes Home. */
void muse_app_view_take_buttons(void);
void muse_app_view_middle(void);
bool muse_app_view_buttons_taken(void);
/* The charm: Muse's face over the app for a talk turn begun in it (the input task), while the app runs on. It ends a few
 * seconds after the turn, or at once (talk_end, any task). */
void muse_app_view_talk(void);
void muse_app_view_talk_end(void);
/* Puts Muse's face over the app for that turn and while the passcode locks the charm, and takes it off again. LVGL's
 * task, each lit frame. */
void muse_app_view_cover_tick(void);
bool muse_app_view_talking(void);   /* any task */
void muse_app_view_size(int *w, int *h, bool *round);
/* A 2 s hold of PRIMARY (the talk button, physical or touch) closes the app
 * or launcher, unless the app has given it back to Muse. Its release after
 * the hold reaches nobody. */
int muse_app_view_exit_button(void);

/* Which buttons this board reports, as 1 << MUSE_APP_BUTTON_*. */
unsigned muse_app_view_buttons_present(void);

/* Keypad navigation for the app (its ui_navigation): while set, fn gets each
 * press of UP, DOWN, LEFT, RIGHT, ENTER and BACK (MUSE_APP_BUTTON_*) before
 * the app, which doesn't see the ones it takes (returns true for). Called on
 * the input task. NULL turns it off; closing the view does too. */
typedef bool (*muse_app_view_nav_fn)(int button);
void muse_app_view_set_nav(muse_app_view_nav_fn fn);

/* What opens the apps' launcher when the user picks Apps in Settings (from
 * LVGL's task: copy and return), and Settings asking for it. With an app's id,
 * or one of the charm's own screens in the launcher, that instead. It comes in from the right, or with from_left from
 * there. False if nothing is set. */
#define MUSE_SCREEN_ACTIVITY "@activity"   /* no app's id has an @ */
#define MUSE_SCREEN_STORE "@store"
#define MUSE_SCREEN_SETTINGS "@settings"
void muse_app_view_set_home(void (*open)(const char *app, bool from_left));
/* An installed app's name in the launcher; false if there's none with that ID. The runtime sets who knows it. Any task. */
#define MUSE_APP_TITLE_MAX 48
void muse_app_view_set_titles(bool (*title)(const char *id, char out[MUSE_APP_TITLE_MAX]));
bool muse_app_view_title(const char *id, char out[MUSE_APP_TITLE_MAX]);
bool muse_app_view_home(const char *app, bool from_left);

/* A call or the video view is starting: closes the app first. */
void muse_app_view_preempt(int reason);
/* The charm is about to turn off or restart: closes the app and waits until it has saved, 3 s at most. Not from the
 * app's task or LVGL's. */
void muse_app_view_finish(void);

/* Muse UI hooks. tick: any task; true while the view covers
 * the face. buttons: the input task; returns the edges it didn't take.
 * power: true if it took the power key to close the app. */
bool muse_app_view_tick(void);
unsigned muse_app_view_buttons(unsigned ev);
bool muse_app_view_power(void);
/* The same from a swipe: what it covers comes in that way. */
bool muse_app_view_leave(muse_charm_move_t move);
/* Whether pulling the view down leaves it (muse_nav_core.h), asked on the LVGL task as a finger lands, and again once it has
 * pulled far enough: what it landed on may have changed. Without fn, never. Opening and closing the view clear it. */
typedef bool (*muse_app_view_pull_fn)(bool landing);
void muse_app_view_set_pull(muse_app_view_pull_fn fn);
bool muse_app_view_pulls(bool landing);

#ifdef __cplusplus
}
#endif
