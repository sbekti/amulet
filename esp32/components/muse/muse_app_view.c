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

#include "muse_app_view.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "muse_board.h"
#include "muse_link.h"
#include "muse_local_press.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_voice.h"
#include "muse_charm_ui.h"
#if CONFIG_MUSE_VIDEO
#include "muse_video.h"
#endif

static const char *TAG = "muse_app_view";

#define LONG_PRESS_US (600 * 1000)
#define EXIT_HOLD_US (2000 * 1000)   /* the exit button held this long closes the app */
#define FINISH_MS 3000               /* an app closing before a restart: longer than its saves may take (muse_apps.c) */

static atomic_bool s_open;          /* the root exists and covers the face */
static atomic_uint s_app_down;      /* held buttons (bit per muse_app_view_buttons() row) whose press the app got */
static atomic_bool s_buttons_taken;
static atomic_bool s_talk_to_muse;  /* the talk key records for Muse, not the app */
static atomic_bool s_talking;       /* so too, with Muse's face over the app */
static muse_app_view_cbs_t s_cbs;
static lv_obj_t *s_root;            /* under LVGL's lock */
static atomic_int s_leaves;         /* how what it covers comes in as it goes, a muse_charm_move_t: up for home */
static lv_obj_t *s_close;
static bool s_touch_down;           /* LVGL's task */
static esp_timer_handle_t s_long_timer;
static atomic_int s_long_button;    /* the button whose long press is pending, 0 for none */
static esp_timer_handle_t s_exit_timer;
static atomic_bool s_exit_swallow;  /* the hold closed the app: its release goes to nobody */
static _Atomic(muse_app_view_nav_fn) s_nav;  /* the app's keypad navigation, if on */
static _Atomic(muse_app_view_pull_fn) s_pull;

void muse_app_view_lock(void)
{
    if (muse_board && muse_board->display_lock) {
        muse_board->display_lock(-1);
    }
}

void muse_app_view_unlock(void)
{
    if (muse_board && muse_board->display_lock) {
        muse_board->display_unlock();
    }
}

/* A full-screen label under an app, for a radio mode's wait: one cover for
 * every such mode, Spectrum's and the radio device's alike. */
void muse_app_view_cover(const char *text)
{
    static lv_obj_t *cover;
    muse_app_view_lock();
    if (!cover) {
        cover = lv_label_create(lv_screen_active());
        lv_obj_remove_style_all(cover);
        lv_obj_set_size(cover, lv_pct(100), lv_pct(100));
        lv_obj_add_flag(cover, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it is there to touch */
        lv_obj_set_style_bg_color(cover, lv_color_hex(MUSE_CHARM_BACKGROUND), 0);
        lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(cover, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
        lv_obj_set_style_text_align(cover, LV_TEXT_ALIGN_CENTER, 0);
        muse_charm_text(cover, MUSE_CHARM_LABEL);
        lv_obj_set_style_pad_top(cover, (lv_display_get_vertical_resolution(NULL) - lv_font_get_line_height(muse_charm_font(MUSE_CHARM_LABEL))) / 2, 0);
    }
    if (strcmp(lv_label_get_text(cover), text)) lv_label_set_text(cover, text);
    muse_app_view_unlock();
}

lv_obj_t *muse_app_view_root(void)
{
    return s_root;
}

static void emit(int type, int a, int b)
{
    if (s_cbs.input && atomic_load(&s_open)) {
        s_cbs.input(type, a, b);
    }
}

static void on_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (indev) {
        lv_indev_get_point(indev, &p);
    }
    muse_state_poke();   /* touch keeps the screen awake, as on the face */
    if (code == LV_EVENT_PRESSED) {
        s_touch_down = true;
        emit(MUSE_APP_EV_TOUCH_DOWN, p.x, p.y);
    } else if (code == LV_EVENT_PRESSING && s_touch_down) {
        emit(MUSE_APP_EV_TOUCH_MOVE, p.x, p.y);
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_touch_down) {
        s_touch_down = false;
        emit(MUSE_APP_EV_TOUCH_UP, p.x, p.y);
    }
}

static void on_gesture(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_LEFT: emit(MUSE_APP_EV_GESTURE, MUSE_APP_GESTURE_LEFT, 0); break;
    case LV_DIR_RIGHT: emit(MUSE_APP_EV_GESTURE, MUSE_APP_GESTURE_RIGHT, 0); break;
    case LV_DIR_TOP: emit(MUSE_APP_EV_GESTURE, MUSE_APP_GESTURE_UP, 0); break;
    case LV_DIR_BOTTOM: emit(MUSE_APP_EV_GESTURE, MUSE_APP_GESTURE_DOWN, 0); break;
    default: break;
    }
}

static void on_long(void *arg)
{
    (void)arg;
    int button = atomic_exchange(&s_long_button, 0);
    if (button) {
        emit(MUSE_APP_EV_BUTTON, button, MUSE_APP_BTN_LONG);
    }
}

/* The exit button held for EXIT_HOLD_US: as the power key, on every board. */
static void on_exit_hold(void *arg)
{
    (void)arg;
    if (atomic_load(&s_open) && s_cbs.exit) {
        atomic_store(&s_exit_swallow, true);
        atomic_store(&s_long_button, 0);
        atomic_store(&s_leaves, MUSE_CHARM_UP);
        s_cbs.exit(MUSE_APP_STOP_USER);
    }
}

int muse_app_view_exit_button(void)
{
    if (muse_board && muse_board->app_touch_exit) return 0;
#if CONFIG_MUSE_APPS_NAV
    /* The talk button's hold is the app's own: BOOT's goes home. */
    if (muse_board && muse_board->touch) return MUSE_APP_BUTTON_SECONDARY;
#endif
    return MUSE_APP_BUTTON_PRIMARY;
}

static bool video_open(void)
{
#if CONFIG_MUSE_VIDEO
    return muse_video_is_open();
#else
    return false;
#endif
}

static void on_close_click(lv_event_t *e)
{
    (void)e;
    if (muse_link_state() != MUSE_LINK_CONFIRM && !muse_local_press_prompting())
        muse_app_view_power();
}

static void remove_close(void)
{
    if (s_close) lv_obj_delete(s_close);
    s_close = NULL;
}

/* Muse's face is over the app: for a talk turn begun in it, or while the charm is locked and lit. Its dim look holds
 * nothing private, so that stays. */
static bool covered(void)
{
#if CONFIG_MUSE_AMBIENT
    if (muse_state_dim() == MUSE_DIM_APP) return false;
#endif
    return muse_app_view_talking() || muse_passcode_locked();
}

bool muse_app_view_open(const muse_app_view_cbs_t *cbs)
{
    if (!muse_board || !muse_board->display_lock) {
        return false;
    }
    if (!s_long_timer) {
        const esp_timer_create_args_t args = { .callback = on_long, .name = "app_long" };
        if (esp_timer_create(&args, &s_long_timer) != ESP_OK) {
            return false;
        }
    }
    if (!s_exit_timer) {
        const esp_timer_create_args_t args = { .callback = on_exit_hold, .name = "app_exit" };
        if (esp_timer_create(&args, &s_exit_timer) != ESP_OK) {
            return false;
        }
    }
    muse_app_view_lock();
    remove_close();
    int32_t place = -1;   /* the last one's, under a panel that covers it */
    if (s_root) {
        place = lv_obj_get_index(s_root);
        lv_obj_delete(s_root);
    }
    s_root = lv_obj_create(lv_screen_active());
    /* A sibling of the app root stays above widgets the app creates later. */
    if (s_root && muse_board->app_touch_exit) {
        s_close = lv_button_create(lv_screen_active());
        lv_obj_t *label = s_close ? lv_label_create(s_close) : NULL;
        if (label) {
            lv_obj_set_size(s_close, 64, 34);
            lv_obj_align(s_close, LV_ALIGN_TOP_MID, 0, 8);
            lv_label_set_text(label, "Close");
            lv_obj_center(label);
            lv_obj_add_event_cb(s_close, on_close_click, LV_EVENT_CLICKED, NULL);
        } else {
            remove_close();
            lv_obj_delete(s_root);
            s_root = NULL;
        }
    }
    if (s_root) {
        lv_obj_remove_style_all(s_root);
        lv_obj_set_pos(s_root, 0, 0);
        lv_obj_set_size(s_root, muse_board->width, muse_board->height);
        /* Opaque, so LVGL starts drawing an area from here instead of the face. */
        lv_obj_set_style_bg_color(s_root, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(s_root, lv_color_white(), 0);
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN);
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_event_cb(s_root, on_gesture, LV_EVENT_GESTURE, NULL);
        if (s_close) lv_obj_move_foreground(s_close);
        if (place >= 0) lv_obj_move_to_index(s_root, place);
        lv_obj_set_flag(s_root, LV_OBJ_FLAG_HIDDEN, covered());
        s_touch_down = false;
        s_cbs = *cbs;
        atomic_store(&s_pull, NULL);
        atomic_store(&s_buttons_taken, false);
        atomic_store(&s_talk_to_muse, false);
        atomic_store(&s_talking, false);
        /* A press held from before (another app's) is no longer this view's:
         * neither its release nor its hold timers. */
        atomic_store(&s_app_down, 0);
        atomic_store(&s_long_button, 0);
        esp_timer_stop(s_long_timer);
        esp_timer_stop(s_exit_timer);
        muse_app_view_set_app(false, false, false);
        atomic_store(&s_leaves, MUSE_CHARM_BACK);
        atomic_store(&s_open, true);
        if (place < 0) muse_ui_close_panels(MUSE_CHARM_STAY);
        /* A call or the video view that started meanwhile found no view to
         * stop (each checks after it's on, we after we are): a call's hang-up
         * buttons stay its own, and the video keeps the screen. */
        if (muse_voice_in_call() || video_open()) {
            atomic_store(&s_open, false);
            remove_close();
            lv_obj_delete(s_root);
            s_root = NULL;
        }
    }
    muse_app_view_unlock();
    if (!s_root && !muse_voice_in_call() && !video_open()) {
        ESP_LOGW(TAG, "no memory for the app's screen");
    }
    return s_root != NULL;
}

void muse_app_view_close(void)
{
    atomic_store(&s_open, false);
    atomic_store(&s_talking, false);
    muse_app_view_set_app(false, false, false);
    atomic_store(&s_nav, NULL);
    atomic_store(&s_pull, NULL);
    atomic_store(&s_long_button, 0);
    if (s_long_timer) {
        esp_timer_stop(s_long_timer);
    }
    if (s_exit_timer) {
        esp_timer_stop(s_exit_timer);
    }
    if (!muse_board || !muse_board->display_lock) {
        return;
    }
    muse_app_view_lock();
    remove_close();
    if (s_root) {
        bool shown = !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete(s_root);   /* and every object the app made */
        s_root = NULL;
        if (shown) {
            lv_obj_invalidate(lv_screen_active());
            muse_ui_uncovered(atomic_load(&s_leaves));
        }
    }
    muse_app_view_unlock();
}

void muse_app_view_hide(void)
{
    muse_app_view_lock();
    if (s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        muse_ui_uncovered(atomic_load(&s_leaves));
    }
    muse_app_view_unlock();
}

bool muse_app_view_enter(muse_charm_move_t move)
{
    muse_app_view_lock();
    bool shown = s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    if (shown) {
        muse_charm_slide_in(s_root, move);
    }
    muse_app_view_unlock();
    return shown;
}

bool muse_app_view_is_open(void)
{
    return atomic_load(&s_open);
}

void muse_app_view_set_pull(muse_app_view_pull_fn fn)
{
    atomic_store(&s_pull, fn);
}

bool muse_app_view_pulls(bool landing)
{
    muse_app_view_pull_fn pulls = atomic_load(&s_pull);
    return pulls && pulls(landing);
}

void muse_app_view_set_nav(muse_app_view_nav_fn fn)
{
    atomic_store(&s_nav, fn);
}

static atomic_bool s_app_running, s_wish_ambient, s_wish_keep_awake, s_game_controls;

void muse_app_view_set_app(bool running, bool ambient, bool keep_awake)
{
    atomic_store(&s_app_running, running);
    atomic_store(&s_wish_ambient, ambient);
    atomic_store(&s_wish_keep_awake, keep_awake);
    if (!running) atomic_store(&s_game_controls, false);
}

bool muse_app_view_app_running(void) { return atomic_load(&s_open) && atomic_load(&s_app_running); }
bool muse_app_view_ambient(void) { return muse_app_view_app_running() && atomic_load(&s_wish_ambient); }
bool muse_app_view_keep_awake(void) { return muse_app_view_app_running() && atomic_load(&s_wish_keep_awake); }

void muse_app_view_set_game_controls(bool on) { atomic_store(&s_game_controls, on && atomic_load(&s_app_running)); }
bool muse_app_view_game_controls(void) { return muse_app_view_app_running() && atomic_load(&s_game_controls); }

void muse_app_view_talk_to_muse(bool on)
{
    atomic_store(&s_talk_to_muse, on);
}

#define TALK_STAY_US (5 * 1000000LL)   /* to read what Muse said last */

void muse_app_view_take_buttons(void)
{
    atomic_store(&s_buttons_taken, true);
}

void muse_app_view_middle(void)
{
    emit(MUSE_APP_EV_BUTTON, MUSE_APP_BUTTON_ENTER, MUSE_APP_BTN_DOWN);
}

bool muse_app_view_buttons_taken(void)
{
    return atomic_load(&s_open) && atomic_load(&s_buttons_taken);
}

bool muse_app_view_talking(void)
{
    return atomic_load(&s_talking);
}

void muse_app_view_talk(void)
{
    atomic_store(&s_talking, atomic_load(&s_open));
}

void muse_app_view_talk_end(void)
{
    atomic_store(&s_talking, false);
}

void muse_app_view_cover_tick(void)
{
    static int64_t busy_at;
    static bool talked, was_covered;
    if (muse_app_view_talking()) {
        muse_mode_t mode = muse_state_mode(NULL);
        int64_t now = esp_timer_get_time();
        if (!talked || mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING) busy_at = now;
        else if (now - busy_at > TALK_STAY_US) muse_app_view_talk_end();
    }
    talked = muse_app_view_talking();
    bool cover = covered();
    if (s_root && (cover || (was_covered && atomic_load(&s_open))) && cover != lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(s_root, LV_OBJ_FLAG_HIDDEN, cover);
    }
    was_covered = cover;
}

void muse_app_view_size(int *w, int *h, bool *round)
{
    *w = muse_board ? muse_board->width : 0;
    *h = muse_board ? muse_board->height : 0;
    *round = muse_board && muse_board->round;
}

unsigned muse_app_view_buttons_present(void)
{
    if (!muse_board) {
        return 0;
    }
    unsigned b = muse_app_view_exit_button() ? 1u << MUSE_APP_BUTTON_PRIMARY : 0;
    /* Both arrive as SECONDARY. An aux label naming the talk button (one
     * button doing both, as on the JC3248W535) isn't a second button. */
    const char *aux = muse_board->aux_button, *talk = muse_board->talk_button;
    if ((aux && !(talk && !strcmp(aux, talk))) || muse_board->speaker_button) {
        b |= 1u << MUSE_APP_BUTTON_SECONDARY;
    }
    if (muse_board->keyboard) {
        b |= (1u << MUSE_APP_BUTTON_UP) | (1u << MUSE_APP_BUTTON_DOWN) | (1u << MUSE_APP_BUTTON_LEFT) |
             (1u << MUSE_APP_BUTTON_RIGHT) | (1u << MUSE_APP_BUTTON_ENTER) | (1u << MUSE_APP_BUTTON_BACK);
    }
    return b;
}

static EXT_RAM_BSS_ATTR char s_last_title[48];   /* under LVGL's lock, as its peak */
static EXT_RAM_BSS_ATTR size_t s_last_peak;

void muse_app_view_set_last(const char *title, size_t peak)
{
    muse_app_view_lock();
    strlcpy(s_last_title, title, sizeof(s_last_title));
    s_last_peak = peak;
    muse_app_view_unlock();
}

const char *muse_app_view_last(size_t *peak)
{
    *peak = s_last_peak;
    return s_last_title[0] ? s_last_title : NULL;
}

static atomic_size_t s_storage_used, s_storage_total;

void muse_app_view_set_storage(size_t used, size_t total)
{
    atomic_store(&s_storage_used, used);
    atomic_store(&s_storage_total, total);
}

void muse_app_view_storage(size_t *used, size_t *total)
{
    *used = atomic_load(&s_storage_used);
    *total = atomic_load(&s_storage_total);
}

static void (*_Atomic s_home)(const char *app, bool from_left);

void muse_app_view_set_home(void (*open)(const char *app, bool from_left))
{
    atomic_store(&s_home, open);
}

bool muse_app_view_home(const char *app, bool from_left)
{
    void (*open)(const char *, bool) = atomic_load(&s_home);
    if (!open) {
        return false;
    }
    open(app, from_left);
    return true;
}

static bool (*_Atomic s_title)(const char *id, char *out);

void muse_app_view_set_titles(bool (*title)(const char *id, char out[MUSE_APP_TITLE_MAX])) { atomic_store(&s_title, title); }

bool muse_app_view_title(const char *id, char out[MUSE_APP_TITLE_MAX])
{
    bool (*title)(const char *, char *) = atomic_load(&s_title);
    return title && title(id, out);
}

void muse_app_view_preempt(int reason)
{
    if (atomic_load(&s_open) && s_cbs.exit) {
        s_cbs.exit(reason);
    }
}

void muse_app_view_finish(void)
{
    muse_app_view_preempt(MUSE_APP_STOP_UPDATE);
    for (int ms = 0; ms < FINISH_MS && atomic_load(&s_open); ms += 20) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

bool muse_app_view_tick(void)
{
    return atomic_load(&s_open) && !covered();
}

/* ---- Buttons (the input task) ---- */

static void button_edge(int button, bool press, bool release)
{
    muse_state_poke();
    bool taken = atomic_load(&s_buttons_taken);
    bool exit_button = !taken && button == muse_app_view_exit_button();
    if (press) {
        if (exit_button) {
            atomic_store(&s_exit_swallow, false);
        }
        if (!taken) muse_voice_tap_sound();
        emit(MUSE_APP_EV_BUTTON, button, MUSE_APP_BTN_DOWN);
        if (!release && s_long_timer) {
            atomic_store(&s_long_button, button);
            esp_timer_stop(s_long_timer);
            esp_timer_start_once(s_long_timer, LONG_PRESS_US);
        }
        if (!release && exit_button && s_exit_timer) {
            esp_timer_stop(s_exit_timer);
            esp_timer_start_once(s_exit_timer, EXIT_HOLD_US);
        }
    }
    if (release) {
        if (atomic_load(&s_long_button) == button) {
            atomic_store(&s_long_button, 0);
            esp_timer_stop(s_long_timer);
        }
        if (exit_button && s_exit_timer) {
            esp_timer_stop(s_exit_timer);
            if (atomic_exchange(&s_exit_swallow, false)) {
                return;   /* the hold closed the app: not a press for whatever is shown now */
            }
        }
        emit(MUSE_APP_EV_BUTTON, button, MUSE_APP_BTN_UP);
    }
}

unsigned muse_app_view_buttons(unsigned ev)
{
    /* A pairing prompt (drawn above the app) still takes its confirming press. */
    if (!atomic_load(&s_open) || muse_link_state() == MUSE_LINK_CONFIRM) {
        return ev;
    }
    /* Buttons with a press and a release edge. */
    static const struct {
        unsigned press, release;
        int button;
    } held[] = {
        { MUSE_BTN_TALK_PRESS, MUSE_BTN_TALK_RELEASE, MUSE_APP_BUTTON_PRIMARY },
        { MUSE_BTN_SPEAKER_PRESS, MUSE_BTN_SPEAKER_RELEASE, MUSE_APP_BUTTON_SECONDARY },
        { MUSE_BTN_AUX_PRESS, MUSE_BTN_AUX_RELEASE, MUSE_APP_BUTTON_SECONDARY },
    };
    /* Navigation keys report presses only. */
    static const struct {
        unsigned bit;
        int button;
    } keys[] = {
        { MUSE_BTN_UP, MUSE_APP_BUTTON_UP },       { MUSE_BTN_DOWN, MUSE_APP_BUTTON_DOWN },
        { MUSE_BTN_LEFT, MUSE_APP_BUTTON_LEFT },   { MUSE_BTN_RIGHT, MUSE_APP_BUTTON_RIGHT },
        { MUSE_BTN_ENTER, MUSE_APP_BUTTON_ENTER }, { MUSE_BTN_ESCAPE, MUSE_APP_BUTTON_BACK },
    };
    bool talk_to_muse = atomic_load(&s_talk_to_muse) || muse_app_view_talking();
    bool locked = muse_passcode_locked();
    for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
        if (muse_board && muse_board->app_touch_exit && held[i].button == MUSE_APP_BUTTON_PRIMARY) continue;
        if (talk_to_muse && held[i].button == MUSE_APP_BUTTON_PRIMARY) {
            if (ev & (held[i].press | held[i].release)) {
                /* The firmware's gesture now: its release must reach the
                 * firmware even if the app takes the key back meanwhile, and
                 * the app's hold timers for it stop. */
                atomic_fetch_and(&s_app_down, ~(1u << i));
                if (atomic_load(&s_long_button) == held[i].button) {
                    atomic_store(&s_long_button, 0);
                    esp_timer_stop(s_long_timer);
                }
                if (held[i].button == muse_app_view_exit_button() && s_exit_timer) {
                    esp_timer_stop(s_exit_timer);
                }
            }
            continue;   /* left for Muse's push-to-talk */
        }
        unsigned bits = ev & (held[i].press | held[i].release);
        if (!bits) {
            continue;
        }
        unsigned row = 1u << i;
        bool was_down = atomic_load(&s_app_down) & row;
        if (locked) {   /* no press is the app's, only the end of one it has */
            if (was_down && (bits & held[i].release)) {
                ev &= ~held[i].release;
                atomic_fetch_and(&s_app_down, ~row);
                button_edge(held[i].button, false, true);
            }
            continue;
        }
        if (!(bits & held[i].press) && !was_down) {
            /* Released after a press the app never got (one made before it
             * opened, holding push-to-talk or recording): the firmware's, so
             * the mic closes as it would without the app. */
            continue;
        }
        ev &= ~bits;
        bool press = bits & held[i].press, release = bits & held[i].release;
        if (release && !was_down) {
            /* Both edges in one poll with the button up for the app: a tap
             * for it, and the release also reaches the firmware, ending a
             * press it holds from before the app opened. */
            ev |= held[i].release;
        } else if (release) {
            /* Both edges in one poll after the app's press: let go, then
             * pressed again, so the release comes first and the new press is held. */
            atomic_fetch_and(&s_app_down, ~row);
            button_edge(held[i].button, false, true);
            release = false;
            if (!press) {
                continue;
            }
        }
        if (muse_state_asleep()) {
            muse_state_set_asleep(false); /* a press on a dark screen only wakes it */
            continue;
        }
        if (!release) {
            atomic_fetch_or(&s_app_down, row);
        }
        button_edge(held[i].button, true, release);
    }
    for (size_t i = 0; !locked && i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (!(ev & keys[i].bit)) {
            continue;
        }
        ev &= ~keys[i].bit;
        if (muse_state_asleep()) {
            muse_state_set_asleep(false);
            continue;
        }
        muse_app_view_nav_fn nav = atomic_load(&s_nav);
        if (nav && nav(keys[i].button)) {
            muse_state_poke();   /* taken by the app's navigation */
            continue;
        }
        button_edge(keys[i].button, true, true);
    }
    return ev;
}

bool muse_app_view_power(void)
{
    return muse_app_view_leave(MUSE_CHARM_UP);
}

bool muse_app_view_leave(muse_charm_move_t move)
{
    if (!atomic_load(&s_open)) {
        return false;
    }
#if CONFIG_MUSE_APPS_NAV
    atomic_store(&s_leaves, move);
    muse_app_view_hide();
#else
    (void)move;
#endif
    if (s_cbs.exit) {
        s_cbs.exit(MUSE_APP_STOP_USER);
    }
    return true;
}
