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

#include "muse_theme_lvgl.h"
#include "muse_settings_ui.h"
#include "muse_card.h"
#include "muse_history.h"
#include "muse_settings_card.h"
#include "muse_restart.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#if LV_USE_SNAPSHOT && CONFIG_MUSE_AVATAR_SYNC && CONFIG_MUSE_UI_THEME
#include <stdatomic.h>
#endif

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "mbedtls/platform_util.h"
#include "sdkconfig.h"
#if CONFIG_ESP_HOSTED_ENABLED
#include "esp_wifi.h"
#endif

#include "muse_audio.h"
#include "muse_battery.h"
#include "muse_battery_ui.h"
#include "muse_ble.h"
#include "muse_board.h"
#include "muse_touch.h"
#include "muse_chat.h"
#include "muse_clock.h"
#include "muse_icons.h"
#include "muse_input.h"
#include "muse_lang.h"
#include "muse_keypad.h"
#include "muse_link.h"
#include "muse_passcode.h"
#include "muse_passcode_ui.h"
#include "muse_settings.h"
#include "muse_spk_dsp.h"
#include "muse_motion.h"
#if CONFIG_MUSE_AVATAR_SYNC
#include "muse_avatar.h"
#endif
#include "muse_state.h"
#include "muse_timing.h"
#include "muse_text.h"
#include "muse_type.h"
#include "muse_tz.h"
#include "muse_character.h"
#include "muse_ui.h"
#include "muse_home.h"
#include "muse_vol_show.h"
#include "muse_voice.h"
#include "muse_wakeword_glue.h"
#include "muse_wifi.h"
#include "muse_charm_ui.h"
#if CONFIG_MUSE_CHARM_OTA
#include "muse_charm_update.h"
#if CONFIG_MUSE_CHARM_TAILNET
#include "muse_tailnet.h"
#endif
#include "muse_wireless.h"
#endif
#include "network_proxy.h"
#if CONFIG_MUSE_APP_VIEW
#include "esp_attr.h"
#include "muse_app_view.h"
#endif
#if CONFIG_MUSE_APPS_NAV
#include "driver/temperature_sensor.h"
#endif
#if CONFIG_MUSE_VIDEO
#include "muse_video.h"
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
#include <math.h>
#include "esp_log.h"
#include "esp_random.h"
#include "boards/board_wxm_wg1200.h"
#include "wg1200_card_prompt.h"
#include "wg1200_weather.h"
#include "wxm_boot_mgr.h"
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
#include "muse_call.h"
#endif
/* Developer > Tests > Vibration: through the
 * production haptics engine, which runs with musegadgets BLE (mg_ble.c); the
 * simulator's stands in for it (sim_haptics.c, the same core). */
#if CONFIG_MUSE_GADGET_BLE_AUDIO || CONFIG_MUSE_BOARD_SIMULATOR
#define MUSE_VIB_TESTS 1
#include "mg_haptic_test.h"
#else
#define MUSE_VIB_TESTS 0
#endif

/*
 * The settings card list, scaled from its 466 px design
 * by s = short_side / 466 (clamped 0.5-1.03): column min(330 s, the chord at
 * the list's top less the margins), cards max(44, 58 s) high, radius 18 s,
 * gap 10 s, top 84 s; labels ~20 s, values ~16 s. A board that gives its
 * panel's size (panel_w_mm: the four ESP32 catalog boards) grows the list to
 * the millimeter minimums below (scale_geometry()). Compact panels (240 and
 * under, or narrower than 300) keep their tighter rows.
 */
#define LIST_W_REF 330
#define LIST_TOP_REF 84
#define ROW_H_REF 58
#if CONFIG_MUSE_CHARM_UI
#define MAX_APS MUSE_WIFI_SCAN_MAX   /* all of them: a weak known network shows too */
#else
#define MAX_APS 12
#endif

static int s_list_w = LIST_W_REF, s_list_top = LIST_TOP_REF, s_row_h = ROW_H_REF, s_radius = 18, s_gap = 10;
static int s_pad = 16, s_icon_px = 24, s_icon_gap = 12, s_value_w = 130, s_title_top = 42;
static const lv_font_t *s_font_label = &lv_font_montserrat_20, *s_font_value = &lv_font_montserrat_16;
static const lv_font_t *s_font_title = &lv_font_montserrat_20;

/* Python's round(), half to even, as the reference's renderer rounds. */
static int pr(double v)
{
    return (int)nearbyint(v);
}

/* The menu's physical minimums: a
 * card at least 5.75 mm tall, label capitals 1.4 mm, value capitals 1.15 mm. */
#define MM_CARD 5.75
#define MM_LABEL 1.4
#define MM_VALUE 1.15

static double s_menu_factor = 1.0;   /* the millimeter growth; 1: the pixel layout */
static bool s_bt_onoff;              /* the Bluetooth row says On / Off (no room for "Not connected") */

/* A whole pixel at or above v (the reference's ceil(v - 1e-9)). */
static int up(double v)
{
    return (int)ceil(v - 1e-9);
}

/* The menu's layout, from the top of the
 * panel: title capitals 15 s at 42 s, cards from 84 s, the column the chord
 * at the first card less 14 s each side, labels 14 s and values 11 s tall in
 * the panel's type set (muse_type.h). A board that knows its panel's size
 * (panel_w_mm) and whose list falls below the millimeter minimums grows it by
 * the factor that reaches all three:
 * cards, gap, text, icons and radius x factor, rounded up to whole pixels
 * (then at least the minimum in pixels), padding and the label gap
 * x (1 + factor) / 2, the title at the label size, the list moved down by
 * what the title grew. The type set carries the grown capitals
 * (tools/muse/gen_ui_assets.py). */
static void scale_geometry(void)
{
    int w = muse_board->width, h = muse_board->height;
    int sh = w < h ? w : h;
    double k = sh / 466.0;
    k = k < 0.5 ? 0.5 : k > 1.03 ? 1.03 : k;
    const muse_type_t *type = muse_type(sh);
    s_row_h = pr(ROW_H_REF * k) > 44 ? pr(ROW_H_REF * k) : 44;
    s_radius = pr(18 * k);
    s_gap = pr(10 * k) > 4 ? pr(10 * k) : 4;
    s_list_top = pr(LIST_TOP_REF * k);
    s_pad = pr(16 * k) > 8 ? pr(16 * k) : 8;
    s_icon_px = pr(24 * k) > 14 ? pr(24 * k) : 14;
    s_icon_gap = pr(10 * k) + 2;
    s_value_w = pr(130 * k);
    s_title_top = pr(42 * k) > 4 ? pr(42 * k) : 4;
    s_menu_factor = 1.0;
    if (muse_board->panel_w_mm > 0) {
        double ppm = w / muse_board->panel_w_mm;
        int label = pr(14 * k) > 10 ? pr(14 * k) : 10, value = pr(11 * k) > 9 ? pr(11 * k) : 9;
        int title = pr(15 * k) > 9 ? pr(15 * k) : 9;
        int need_card = up(MM_CARD * ppm), need_label = up(MM_LABEL * ppm), need_value = up(MM_VALUE * ppm);
        double f = (double)need_card / s_row_h;
        f = (double)need_label / label > f ? (double)need_label / label : f;
        f = (double)need_value / value > f ? (double)need_value / value : f;
        if (f > 1.0) {
            int title_gap = s_list_top - (s_title_top + title);
            s_row_h = up(s_row_h * f) > need_card ? up(s_row_h * f) : need_card;
            s_gap = up(s_gap * f);
            s_icon_px = up(s_icon_px * f);
            s_radius = up(s_radius * f);
            s_pad = up(s_pad * (1 + f) / 2);
            s_icon_gap = up(s_icon_gap * (1 + f) / 2);
            s_value_w = pr(130 * k * f);
            label = up(label * f) > need_label ? up(label * f) : need_label;
            int title_caps = label > title ? label : title;
            int top = s_title_top + title_caps + title_gap;
            s_list_top = top > s_list_top ? top : s_list_top;
            s_menu_factor = f;
        }
    }
    int m = pr(14 * k) > 6 ? pr(14 * k) : 6;
    double a = muse_home_safe_half(s_list_top, m), b = muse_home_safe_half(s_list_top + s_row_h, m);
    int chord = (int)(2 * (a < b ? a : b));
    int list_w = pr(LIST_W_REF * k);
    s_list_w = chord < list_w ? chord : list_w;
    /* The generated fonts have text only: the symbols in titles, rows and
     * values (back arrow, check marks, Wi-Fi, refresh, charge) come from
     * LVGL's built-in Montserrat, which carries them. */
    static lv_font_t title_fb, label_fb, value_fb;
    const lv_font_t *sym = sh >= 400 ? &lv_font_montserrat_20 : &lv_font_montserrat_16;
    title_fb = *type->title;
    label_fb = *type->label;
    value_fb = *type->value;
    title_fb.fallback = label_fb.fallback = value_fb.fallback = sym;
    s_font_title = &title_fb;
    s_font_label = &label_fb;
    s_font_value = &value_fb;
    /* A grown list's Bluetooth row says On / Off
     * where its longest state, "Not connected", can't sit whole beside the
     * label (Status keeps the full words). */
    int vgap = pr(0.6 * s_icon_gap) > 6 ? pr(0.6 * s_icon_gap) : 6;
    lv_point_t bt, nc;
    lv_text_get_size(&bt, "Bluetooth", s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&nc, "Not connected", s_font_value, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int room = s_list_w - 2 * s_pad - s_icon_px - s_icon_gap - vgap - bt.x;
    s_bt_onoff = s_menu_factor > 1.0 && (nc.x > room || nc.x > s_value_w);
#if CONFIG_MUSE_CHARM_UI
    /* Wear OS's list instead (muse_charm_ui.h): its button, spacing and type. */
    s_row_h = muse_charm_px(MUSE_CHARM_BUTTON_H);
    s_radius = muse_charm_px(26);
    s_gap = muse_charm_px(4);
    s_pad = muse_charm_px(14);
    s_icon_px = muse_charm_px(MUSE_CHARM_ICON);
    s_icon_gap = muse_charm_px(MUSE_CHARM_ICON_SPACING);
    s_list_w = muse_charm_list_width();
    s_font_title = muse_charm_font(MUSE_CHARM_TITLE);
    s_font_label = muse_charm_font(MUSE_CHARM_LABEL);
    s_font_value = muse_charm_font(MUSE_CHARM_SECONDARY);
#endif
}

#if CONFIG_MUSE_CHARM_UI
#define COLOR_TEXT MUSE_CHARM_ON_SURFACE
#define COLOR_DIM MUSE_CHARM_ON_SURFACE_VARIANT
#define COLOR_CARD MUSE_CHARM_SURFACE
#define COLOR_CARD_PRESSED MUSE_CHARM_SURFACE_HIGH
#define COLOR_ACCENT MUSE_CHARM_PRIMARY
#define COLOR_DANGER MUSE_CHARM_ERROR
#else
#define COLOR_TEXT 0xf2efff
#define COLOR_DIM 0x8b84a8
#define COLOR_CARD 0x1a1530
#define COLOR_CARD_PRESSED 0x2e2552
#define COLOR_ACCENT 0xa77dff
#define COLOR_DANGER 0xff5c5c
#endif
#define COLOR_OK 0x6ff0bf
#define COLOR_WARN 0xffb45c

typedef void (*text_done_cb_t)(const char *text);

/* The screen size the text page is scaled to (see text_px). */
static int s_text_scale = 466;
static lv_obj_t *s_tile;
static lv_obj_t *s_current;
static lv_obj_t *s_proxy;
static char s_proxy_ssid[MUSE_SSID_MAX + 1];
static network_proxy_config_t s_proxy_edit;
#if !CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_proxy_mode;
#endif
static lv_obj_t *s_proxy_host, *s_proxy_port, *s_proxy_user, *s_proxy_pass, *s_proxy_status;
static bool s_proxy_saving;
#if CONFIG_MUSE_UI_THEME
static lv_obj_t *s_appearance,*s_appearance_mode,*s_home_appearance,*s_appearance_status;
#endif
static lv_obj_t *s_home_list;
static lv_obj_t *s_home, *s_wifi, *s_muse, *s_ble, *s_sound, *s_sleep, *s_battery, *s_confirm, *s_text;
#if CONFIG_MUSE_BOARD_WXM_WG1200
static lv_obj_t *s_weather, *s_weatherxm;
#endif
#if CONFIG_MUSE_AVATAR_SYNC
static lv_obj_t *s_avatar, *s_avatar_source, *s_avatar_status, *s_home_avatar, *s_avatar_refresh;
#endif
static lv_obj_t *s_talk, *s_aboutp, *s_dev, *s_tests, *s_vib;
static lv_obj_t *s_passp, *s_pass_lockp;                   /* Passcode and its Lock */
static lv_obj_t *s_facep;                                   /* Home Screen */
static lv_obj_t *s_about_reset;
/* Developer mode (muse_settings_developer()): five taps on About's FW
 * card within 1.5 s of each other turn it on. */
#define DEV_TAPS 5
static int s_fw_taps;
static int64_t s_fw_tap_us;

/*
 * Only home is kept. A sub-page is built when it opens and deleted on the way
 * back, so only the one on screen holds RAM: all of them at once cost ~50 KB,
 * which a board without PSRAM needs for Link's session.
 */
typedef struct page_s {
    lv_obj_t **obj;
    void (*build)(lv_obj_t *tile);
    const struct page_s *parent;   /* back goes there (Developer > Tests > Vibration); NULL: Settings */
} page_t;
static const page_t *s_page;       /* the sub-page on show (NULL: Settings) */
static const page_t *s_shortcut;   /* ...that something else than Settings opened: Back closes Settings */
static bool s_going_back;

/* Home values. */
static lv_obj_t *s_home_wifi, *s_home_muse, *s_home_ble, *s_home_sound, *s_home_sleep, *s_home_battery;
#if !CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_about;   /* the IP under Settings' rows */
#endif
static lv_obj_t *s_home_talk, *s_home_about, *s_home_power, *s_home_dev, *s_home_pass, *s_home_pass_val;
static lv_obj_t *s_home_face;   /* Home Screen */
#if CONFIG_MUSE_VIDEO
static lv_obj_t *s_home_camera;
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
static lv_obj_t *s_home_weather, *s_home_weatherxm;
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
static lv_obj_t *s_home_call;
#endif

/* Wi-Fi page. */
static lv_obj_t *s_wifi_sw, *s_wifi_add, *s_wifi_saved, *s_wifi_scan_btn, *s_wifi_scan_lbl, *s_wifi_list;
#if !CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_wifi_status;
#endif
static uint32_t s_shown_scan_gen = UINT32_MAX;
#if CONFIG_MUSE_CHARM_UI
EXT_RAM_BSS_ATTR
#endif
static muse_wifi_ap_t s_aps[MAX_APS];
#if CONFIG_MUSE_CHARM_UI
EXT_RAM_BSS_ATTR
#endif
static muse_wifi_saved_t s_saved[MUSE_WIFI_SAVED_MAX];
static lv_obj_t *s_saved_vals[MUSE_WIFI_SAVED_MAX];
static int s_saved_n = -1;   /* as listed; -1 before the first fill */
static char s_join_ssid[MUSE_SSID_MAX + 1];

/* Muse page. */
static lv_obj_t *s_muse_status, *s_muse_host, *s_muse_vm, *s_muse_token, *s_muse_sdk_token;
static lv_obj_t *s_link_status, *s_link_reset_lbl;
static int64_t s_sdk_token_bad_us;   /* when an invalid SDK token was entered */
static int64_t s_host_bad_us;        /* when a server this build refuses was entered */
static int64_t s_token_bad_us;       /* when a device token the store refused was entered */

/* Bluetooth page. */
static lv_obj_t *s_ble_sw, *s_ble_status;
#if CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_ble_name, *s_ble_used, *s_ble_pair;
#endif

/* Sound page. */
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
static lv_obj_t *s_notes_sw;
#endif
static lv_obj_t *s_spk_mute;   /* the muted-speaker icon on the Speaker row while speaker_volume is 0 */
static lv_obj_t *s_spk_sw, *s_vol_val, *s_vol_sl, *s_gain_val, *s_gain_sl, *s_bright_val, *s_bright_sl, *s_mic_bar, *s_mic_val;
static bool s_vol_live, s_gain_live;   /* a drag set it live and hasn't ended (saved or put back) */
static lv_obj_t *s_text_val, *s_text_sl;
#if CONFIG_MUSE_WAKEWORD_ENABLE
static lv_obj_t *s_wake_sw;
#endif

/* Sleep page. */
/* The timeout choices; 2 min is the desk boards' default (muse_settings.c). */
static const int SLEEP_CHOICES[] = { 0, 10, 30, 60, 120, 300 };
static const char *const SLEEP_NAMES[] = { "Never", "10 Seconds", "30 Seconds", "1 Minute", "2 Minutes", "5 Minutes" };
/* The Display row's value ("2 min"). */
static const char *const SLEEP_SHORT[] = { "Never", "10 s", "30 s", "1 min", "2 min", "5 min" };
#define SLEEP_COUNT (int)(sizeof(SLEEP_CHOICES) / sizeof(SLEEP_CHOICES[0]))
static lv_obj_t *s_sleep_checks[SLEEP_COUNT], *s_sleep_rows[SLEEP_COUNT];
static int s_sleep_shown = -1;
/* Sleep when charged: Always, Never; only where the board knows when
 * it's charged (muse_board_t.charged). */
#if !CONFIG_MUSE_AMBIENT
static const char *const CHARGED_NAMES[] = { "Always", "Never" };
#endif
static lv_obj_t *s_chg_checks[2], *s_chg_rows[2];
static int s_chg_shown = -1;
/* Rotation, where the board can turn its screen (muse_board_t.set_rotation). */
static const char *const ROTATION_NAMES[] = { "Upright", "90\xc2\xb0 Clockwise", "Upside Down", "90\xc2\xb0 Counterclockwise" };
static lv_obj_t *s_rot_checks[4], *s_rot_popup, *s_rot_btn_lbl;
#if CONFIG_MUSE_AUTO_ROTATE
static lv_obj_t *s_rot_auto_check;
#endif
static int s_rot_pending;

/* Battery page. */
static lv_obj_t *s_batt_status, *s_batt_level, *s_batt_drain, *s_batt_full, *s_batt_off, *s_batt_slept, *s_batt_wakes,
    *s_batt_busy, *s_batt_awake;
static int64_t s_batt_shown_us;
#if CONFIG_MUSE_CHARM_UI
/* Its Charging page, where the board has the choice (muse_board_t.set_charge_ma). */
static const int CHARGE_MA[] = { 100, 200, 300, 400 };
#define CHARGE_COUNT (int)(sizeof(CHARGE_MA) / sizeof(CHARGE_MA[0]))
static lv_obj_t *s_saver_sw, *s_saver_note, *s_charging, *s_charge_value, *s_charge_checks[CHARGE_COUNT];
#endif

/* Text entry page. */
static lv_obj_t *s_text_title, *s_text_ta;
static lv_obj_t *s_text_kp;                 /* a screen under 2" */
static lv_obj_t *s_text_kb, *s_text_show;   /* a bigger one */
static text_done_cb_t s_text_done;
static lv_obj_t *s_text_back;   /* NULL: the app below */
#if CONFIG_MUSE_APPS_ONLINE
static EXT_RAM_BSS_ATTR char s_text_app[32];
#endif

/* ---------- building blocks ---------- */

/* Screen text in Brazilian Portuguese (muse_lang.c); the other languages
 * keep these pages in English. */
#if CONFIG_MUSE_UI_LANG_PT_BR
#define T(en) muse_lang_menu(en)
#else
#define T(en) (en)
#endif

/* Network and phone names can have characters the fonts lack (muse_text.h). */
#define SHOWN_MAX 96

/* Large panels (800x480): the text entry page's bigger keys and type. The
 * card list keeps the layout (scale_geometry()) on every panel. */
static bool wide_layout(void)
{
    return muse_board->width >= 640 && muse_board->height >= 400;
}

static const lv_font_t *settings_font(const lv_font_t *font)
{
#if CONFIG_MUSE_UI_LANG_PT_BR
    /* unscii has no accented letters: Montserrat 16 with the Portuguese ones. */
    if (font == &lv_font_unscii_16) {
        font = &lv_font_montserrat_16;
    }
#endif
    if (!wide_layout()) {
        return muse_lang_montserrat(font);
    }
    if (font == &lv_font_unscii_16 || font == &lv_font_montserrat_16) {
        return muse_lang_montserrat(&lv_font_montserrat_20);
    }
    if (font == &lv_font_montserrat_20) {
        return muse_lang_montserrat(&lv_font_montserrat_28);
    }
    return muse_lang_montserrat(font);
}

/* A label's font with the screen language's letters, at the size given. */
static const lv_font_t *lang_font(const lv_font_t *font)
{
#if CONFIG_MUSE_UI_LANG_PT_BR
    if (font == &lv_font_unscii_16) {
        font = &lv_font_montserrat_16;   /* unscii has no accented letters */
    }
#endif
#if CONFIG_MUSE_CHARM_UI
    /* Every label in Wear's type: small text as a secondary label, the rest as a label. */
    if (font == &lv_font_montserrat_14 || font == &lv_font_montserrat_16) {
        return muse_charm_font(MUSE_CHARM_SECONDARY);
    }
    if (font == &lv_font_montserrat_20 || font == &lv_font_montserrat_28) {
        return muse_charm_font(MUSE_CHARM_LABEL);
    }
#endif
    return muse_lang_montserrat(font);
}

/* A 172 px portrait panel: the text entry page's keypad and its header. */
static bool narrow_panel(void)
{
    return !muse_board->round && muse_board->width <= 200;
}

/* No speaker and no microphone (the LCD-1.28 and LCD-7): no Sound row (the
 * brightness is on Display) and no mic meter. */
static bool screen_only(void)
{
#if CONFIG_MUSE_BOARD_WXM_WG1200
    return false;
#else
    return !muse_board->audio_init && !muse_board->mic_init && !muse_board->epaper;
#endif
}

static void single_line(lv_obj_t *l, int width)
{
    lv_obj_set_width(l, width);
    /* DOTS still wraps into an auto-height label unless both axes are bounded. */
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, 0)));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
}

/* Every Settings font carries the degree sign (the type fonts and their
 * Montserrat fallback), so text whose only non-ASCII is that keeps it. */
static bool degree_only(const char *text)
{
    bool deg = false;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (p[0] == 0xC2 && p[1] == 0xB0) {
            deg = true;
            p++;
        } else if (*p & 0x80) {
            return false;
        }
    }
    return deg;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    char shown[SHOWN_MAX];
    lv_obj_t *l = lv_label_create(parent);
    font = lang_font(font);
    lv_obj_set_style_text_font(l, font, 0);
#if CONFIG_MUSE_CHARM_UI
    muse_charm_text(l, font == s_font_title                         ? MUSE_CHARM_TITLE
                       : font == s_font_value                       ? MUSE_CHARM_SECONDARY
                       : font == muse_charm_font(MUSE_CHARM_SUBTITLE) ? MUSE_CHARM_SUBTITLE
                       : font == muse_charm_font(MUSE_CHARM_BODY)     ? MUSE_CHARM_BODY
                                                                    : MUSE_CHARM_LABEL);
    lv_obj_set_style_text_font(l, font, 0);   /* a symbol font stays itself */
#endif
    muse_theme_set_style_text_color(l, lv_color_hex(color), 0);
    text = T(text);
    lv_label_set_text(l, muse_lang_showable(text) || degree_only(text) ? text : muse_text_showable(text, shown, sizeof(shown)));
    return l;
}

/* The charm UI's shorter label (one line beside a switch or icon), else the classic one. */
#if CONFIG_MUSE_CHARM_UI
#define CHARM_OR(charm, classic) charm
#else
#define CHARM_OR(charm, classic) classic
#endif

static const char ROW_VALUE[] = "row value";   /* a stacked row's value: no line while it's empty (set_text) */
#define NOTE_FLAG LV_OBJ_FLAG_USER_1            /* a note's (after_note()) */

static void set_text(lv_obj_t *l, const char *text)
{
    char shown[SHOWN_MAX];
    text = T(text);
    if (!muse_lang_showable(text) && !degree_only(text)) {
        text = muse_text_showable(text, shown, sizeof(shown));
    }
    if (strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
    if (lv_obj_get_user_data(l) == (void *)ROW_VALUE) {
        lv_obj_set_flag(l, LV_OBJ_FLAG_HIDDEN, !text[0]);   /* the label centres on its own */
    }
}

static lv_obj_t *wrapped(lv_obj_t *list, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = label(list, font, color, text);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

/* An explanation under a control: on the charm, smaller and dimmer than the rows (Wear's BodySmall in Outline). */
static lv_obj_t *note(lv_obj_t *list, const char *text)
{
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *l = wrapped(list, muse_charm_font(MUSE_CHARM_BODY), MUSE_CHARM_OUTLINE, text);
    lv_obj_add_flag(l, NOTE_FLAG);
    if (!text[0]) {   /* no line until it says something (set_text) */
        lv_obj_set_user_data(l, (void *)ROW_VALUE);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    return l;
#else
    return wrapped(list, &lv_font_montserrat_16, COLOR_DIM, text);
#endif
}

/* A line under a page's title, in its header as a Wear dialog's. Else the list's first note. */
static lv_obj_t *subtitle(lv_obj_t *list, const char *text)
{
#if CONFIG_MUSE_CHARM_UI
    return wrapped(lv_obj_get_child(list, 0), muse_charm_font(MUSE_CHARM_BODY), COLOR_DIM, text);
#else
    return wrapped(list, &lv_font_montserrat_16, COLOR_DIM, text);
#endif
}

/* A section's title in a list: Wear's sub-header, or a note. */
static lv_obj_t *section(lv_obj_t *list, const char *text)
{
#if CONFIG_MUSE_CHARM_UI
    return label(muse_charm_subheader(list), muse_charm_font(MUSE_CHARM_SUBTITLE), COLOR_TEXT, text);
#else
    return note(list, text);
#endif
}

static void set_val(lv_obj_t *l, const char *fmt, int v)
{
    char buf[16];
    snprintf(buf, sizeof(buf), fmt, v);
    set_text(l, buf);
}

/* "45 min" or "2 h 3 min" */
#define SPAN_CAP 24
static const char *time_span(int minutes, char out[SPAN_CAP])
{
    if (minutes < 60) {
        snprintf(out, SPAN_CAP, T("%d min"), minutes);
    } else {
        snprintf(out, SPAN_CAP, T("%d h %d min"), minutes / 60, minutes % 60);
    }
    return out;
}

static void go_back(void);

static void on_gesture(lv_event_t *e)
{
    (void)e;
    /* Dragging a slider right isn't a "back" swipe. */
    lv_obj_t *pressed = lv_indev_get_active_obj();
    if (pressed && lv_obj_check_type(pressed, &lv_slider_class)) {
        return;
    }
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) {
        lv_indev_wait_release(lv_indev_active());
        go_back();
    }
}

/* Swipe right on a page to go back. By default a swipe bubbles up past the
 * page to the screen, so the page has to stop it. */
static void catch_swipes(lv_obj_t *p)
{
    lv_obj_remove_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(p, on_gesture, LV_EVENT_GESTURE, NULL);
}

static void on_back(lv_event_t *e)
{
    (void)e;
    go_back();
}

/*
 * A page: its title at the top, and on a sub-page the back
 * chevron in the title ("< SOUND", the whole title a >= 44 px hit
 * area), then a vertically scrolling column of cards.
 */
static lv_obj_t *page(lv_obj_t *tile, const char *title, bool back, lv_obj_t **list_out)
{
#if CONFIG_MUSE_CHARM_UI
    /* Wear's list: the time, the title as its header, then the buttons. Back is the swipe right
     * (and a tap on the title, for the bench's "back"). */
    lv_obj_t *wp = lv_obj_create(tile);
    lv_obj_remove_style_all(wp);
    lv_obj_set_size(wp, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(wp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(wp, LV_OBJ_FLAG_HIDDEN);
    catch_swipes(wp);
    lv_obj_t *wlist = muse_charm_list(wp);
    lv_obj_t *header = muse_charm_header(wlist, T(title));
    if (back) {
        lv_obj_add_flag(header, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(header, on_back, LV_EVENT_CLICKED, NULL);
        lv_obj_set_user_data(wp, header);   /* the bench's "back" (named()) */
    }
    *list_out = wlist;
    return wp;
#endif
    /* Flat short panels, and ones too narrow for the column, get tighter rows. */
    const bool compact = !muse_board->round && (muse_board->height <= 240 || muse_board->width < 300);
    const int list_top = compact ? (back ? 48 : 36) : s_list_top;
    lv_obj_t *p = lv_obj_create(tile);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    catch_swipes(p);

    char text[48];
    snprintf(text, sizeof(text), "%s%s", back ? LV_SYMBOL_LEFT " " : "", title);
    lv_obj_t *hit = lv_obj_create(p);
    lv_obj_remove_style_all(hit);
    lv_obj_set_size(hit, LV_SIZE_CONTENT, 44);
    lv_obj_set_style_pad_hor(hit, 12, 0);
    lv_obj_remove_flag(hit, LV_OBJ_FLAG_SCROLLABLE);
    const lv_font_t *tf = compact ? &lv_font_montserrat_16 : s_font_title;
    lv_obj_t *t = label(hit, tf, COLOR_ACCENT, text);
    lv_obj_center(t);
    /* The title's capitals start at title_top, the hit area
     * centered on them. */
    int title_y = compact ? (back ? 2 : 0)
                          : s_title_top - muse_type_ink_top(tf, 'H') + lv_font_get_line_height(tf) / 2 - 22;
    lv_obj_align(hit, LV_ALIGN_TOP_MID, 0, title_y > 0 ? title_y : 0);
    if (back) {
        lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(hit, on_back, LV_EVENT_CLICKED, NULL);
        lv_obj_set_user_data(p, hit);   /* the bench's "back" (named()) */
    }

    lv_obj_t *list = lv_obj_create(p);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, compact ? muse_board->width - 16 : s_list_w, muse_board->height - list_top);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, list_top);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, compact ? 10 : s_gap, 0);
    /* Clear the page dots on flat panels, or the bottom curve on round ones. */
    lv_obj_set_style_pad_bottom(list, compact ? 32 : muse_board->round ? muse_board->height / 4 : 48, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    *list_out = list;
    return p;
}

/* The first item of a new group in a list (muse_charm_group()). The classic lists don't have them. */
static void group(lv_obj_t *item)
{
#if CONFIG_MUSE_CHARM_UI
    muse_charm_group(item);
#else
    (void)item;
#endif
}

#if CONFIG_MUSE_CHARM_UI
/* A note is about what is above it: what comes after it, item, is a new group. */
static lv_obj_t *after_note(lv_obj_t *item)
{
    int32_t at = lv_obj_get_index(item);
    if (at > 0 && lv_obj_has_flag(lv_obj_get_child(lv_obj_get_parent(item), at - 1), NOTE_FLAG)) group(item);
    return item;
}
#endif

static lv_obj_t *card(lv_obj_t *list, bool clickable)
{
#if CONFIG_MUSE_CHARM_UI
    (void)clickable;
    return after_note(muse_charm_button(list, MUSE_CHARM_ICON));
#endif
    lv_obj_t *c = clickable ? lv_button_create(list) : lv_obj_create(list);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, lv_pct(100), s_row_h);
    lv_obj_set_style_radius(c, s_radius, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    muse_theme_set_style_bg_color(c, lv_color_hex(COLOR_CARD), 0);
    muse_theme_set_style_bg_color(c, lv_color_hex(COLOR_CARD_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_pad_hor(c, s_pad, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, s_icon_gap, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

/* On a grown list (the millimeter minimums) a row's label and value sit
 * with their capitals, not their line boxes, centered on the card. The card's flex row puts the track (the tallest
 * item, `track` px) at (card - track) / 2 and each item centered in it,
 * rounding the track up to even (lv_flex.c); this moves the label from there
 * to the capitals' place. */
static void center_caps(lv_obj_t *l, int track)
{
    const lv_font_t *font = lv_obj_get_style_text_font(l, 0);
    lv_font_glyph_dsc_t g;
    if (s_menu_factor <= 1.0 || !lv_font_get_glyph_dsc(font, &g, 'H', 0)) {
        return;
    }
    int lh = lv_font_get_line_height(font);
    int top = (s_row_h - track) / 2 + (((track + 1) & ~1) - lh) / 2 + muse_type_ink_top(font, 'H');
    int want = (int)floor((s_row_h - g.box_h) / 2.0 + 0.5);
    lv_obj_set_style_translate_y(l, want - top, 0);
}

static void center_row_caps(lv_obj_t *t, lv_obj_t *v, int icon_h)
{
    int track = lv_font_get_line_height(s_font_label);
    if (v && lv_font_get_line_height(s_font_value) > track) {
        track = lv_font_get_line_height(s_font_value);
    }
    track = icon_h > track ? icon_h : track;
    center_caps(t, track);
    if (v) {
        center_caps(v, track);
    }
}

/* 240 px wide and narrower (the round 240s, the 172 px portrait): a label and
 * its value don't fit side by side, so the rows stack them, in 16 px type that
 * wraps rather than ends in "...", the cards growing with it (main's look). */
static bool stacked_rows(void)
{
#if CONFIG_MUSE_CHARM_UI
    return true;   /* Wear's button: its label, the value as a secondary label under it */
#else
    return muse_board->width < 300;
#endif
}

#if CONFIG_MUSE_CHARM_UI
/* The Material icon for each LVGL symbol a row or button leads with. */
static const struct {
    const char *symbol, *icon;
} CHARM_SYMBOLS[] = {
    { LV_SYMBOL_REFRESH, MUSE_CHARM_ICON_REFRESH },   { LV_SYMBOL_EDIT, MUSE_CHARM_ICON_EDIT },
    { LV_SYMBOL_EYE_CLOSE, MUSE_CHARM_ICON_BEDTIME }, { LV_SYMBOL_POWER, MUSE_CHARM_ICON_POWER_SETTINGS_NEW },
    { LV_SYMBOL_TRASH, MUSE_CHARM_ICON_DELETE },      { LV_SYMBOL_IMAGE, MUSE_CHARM_ICON_PALETTE },
    { LV_SYMBOL_LIST, MUSE_CHARM_ICON_APPS },         { LV_SYMBOL_EYE_OPEN, MUSE_CHARM_ICON_WB_SUNNY },
    { LV_SYMBOL_WIFI, MUSE_CHARM_ICON_WIFI },         { LV_SYMBOL_CHARGE, MUSE_CHARM_ICON_BOLT },
    { LV_SYMBOL_PLUS, MUSE_CHARM_ICON_ADD },          { LV_SYMBOL_SETTINGS, MUSE_CHARM_ICON_SETTINGS },
    { LV_SYMBOL_DOWNLOAD, MUSE_CHARM_ICON_DOWNLOAD }, { LV_SYMBOL_VOLUME_MAX, MUSE_CHARM_ICON_VOLUME_UP },
    { LV_SYMBOL_LOOP, MUSE_CHARM_ICON_RESTART_ALT },
};

/* The icon for text that starts with one of those symbols (its length in *len), else NULL. */
static const char *charm_symbol(const char *text, size_t *len)
{
    for (size_t i = 0; i < sizeof(CHARM_SYMBOLS) / sizeof(CHARM_SYMBOLS[0]); i++) {
        size_t n = strlen(CHARM_SYMBOLS[i].symbol);
        if (!strncmp(text, CHARM_SYMBOLS[i].symbol, n)) {
            *len = n;
            return CHARM_SYMBOLS[i].icon;
        }
    }
    return NULL;
}
#endif

/* A stacked row's label or value: Montserrat 16, or Wear's label and secondary label. */
static const lv_font_t *stacked_font(bool value)
{
#if CONFIG_MUSE_CHARM_UI
    return value ? s_font_value : s_font_label;
#else
    (void)value;
    return &lv_font_montserrat_16;
#endif
}

/* Make a card grow with what it holds (stacked panels): at least min_h. */
static void card_grows(lv_obj_t *c, int min_h)
{
#if CONFIG_MUSE_CHARM_UI
    (void)c;
    (void)min_h;
    return;   /* Wear's button already grows with its labels, from 52 dp */
#endif
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(c, min_h, 0);
    lv_obj_set_style_pad_ver(c, 6, 0);
}

/* A label the given width that wraps: nothing cut. */
static void wraps(lv_obj_t *l, int32_t width)
{
    lv_obj_set_width(l, width);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
}

/* A stacked row's label and value column (its user data): row_card() steps over it. */
static const char ROW_COLUMN[] = "row column";

/* The card a row's value sits on, on one line or stacked. */
__attribute__((unused)) static lv_obj_t *row_card(lv_obj_t *value)   /* the bench's actions; the tests */
{
    lv_obj_t *p = lv_obj_get_parent(value);
    return lv_obj_get_user_data(p) == (void *)ROW_COLUMN ? lv_obj_get_parent(p) : p;
}

/* A row's label, a row with no icon (on one line, or stacked). */
static lv_obj_t *row_label(lv_obj_t *c)
{
    lv_obj_t *l = lv_obj_get_child(c, 0);
    return lv_obj_get_user_data(l) == (void *)ROW_COLUMN ? lv_obj_get_child(l, 0) : l;
}

/* A row on a stacked panel (main's): the icon (a symbol, or one of the
 * standard icons if img), then the label and its value under it in 16 px,
 * each wrapping, the card growing with them. */
static lv_obj_t *stacked_row(lv_obj_t *list, const char *icon, bool img, muse_icon_t img_icon, const char *text,
                             lv_obj_t **value_out, lv_event_cb_t cb, void *user)
{
    lv_obj_t *c = card(list, cb != NULL);
    card_grows(c, value_out ? 60 : 48);
#if CONFIG_MUSE_CHARM_UI
    size_t symbol_len;
    const char *charm = img ? muse_charm_icon_for(img_icon) : icon ? charm_symbol(icon, &symbol_len) : NULL;
    if (charm) {
        muse_charm_icon(c, charm, COLOR_ACCENT);
        img = false;
        icon = NULL;
    }
#endif
#if MUSE_HOME_UI
    if (img) {
        muse_icon_create(c, img_icon, s_icon_px, COLOR_ACCENT);
    }
#else
    (void)img;
    (void)img_icon;
#endif
    if (icon) {
        label(c, &lv_font_montserrat_20, COLOR_ACCENT, icon);
    }
    lv_obj_t *col = lv_obj_create(c);
    lv_obj_remove_style_all(col);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   /* a tap is the card's */
    lv_obj_set_user_data(col, (void *)ROW_COLUMN);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 2, 0);
    lv_obj_t *t = label(col, stacked_font(false), COLOR_TEXT, text);
    wraps(t, lv_pct(100));
#if CONFIG_MUSE_CHARM_UI
    if (cb && !value_out && !charm && !icon && !img) {
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    }
#endif
    /* "Other Network..." too long for its line: the line breaks at its last space, not inside the "..." (a '.' is
     * a place LVGL may break). */
    const char *shown = lv_label_get_text(t);
    size_t n = strlen(shown);
    const char *space = strrchr(shown, ' ');
    if (n > 3 && !strcmp(shown + n - 3, "...") && space && n < SHOWN_MAX) {
        int room = s_list_w - 2 * s_pad - (img ? s_icon_px + s_icon_gap : icon ? 20 + s_icon_gap : 0);
        lv_point_t sz;
        lv_text_get_size(&sz, shown, stacked_font(false), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x > room) {
            char broken[SHOWN_MAX];
            memcpy(broken, shown, n + 1);
            broken[space - shown] = '\n';
            lv_label_set_text(t, broken);
        }
    }
    if (value_out) {
        *value_out = label(col, stacked_font(true), COLOR_DIM, "");
        wraps(*value_out, lv_pct(100));
#if CONFIG_MUSE_CHARM_UI
        lv_obj_set_user_data(*value_out, (void *)ROW_VALUE);
        lv_obj_add_flag(*value_out, LV_OBJ_FLAG_HIDDEN);
#endif
    }
    if (cb) {
        lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, user);
    }
    return c;
}

/* Tappable row: icon, text, right-aligned value. */
/* Without cb, the row only shows its value. `img` says an icon_row() will
 * put an icon image in front. */
static lv_obj_t *row_with(lv_obj_t *list, const char *icon, bool img, const char *text, lv_obj_t **value_out,
                          lv_event_cb_t cb, void *user)
{
    lv_obj_t *c = card(list, cb != NULL);
    lv_obj_t *sym = icon ? label(c, s_font_label, COLOR_ACCENT, icon) : NULL;
    lv_obj_t *t = label(c, s_font_label, COLOR_TEXT, text);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_set_height(t, lv_font_get_line_height(s_font_label));   /* one line, "…" past it */
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    if (value_out) {
        lv_obj_t *v = label(c, s_font_value, COLOR_DIM, "");
        int max_w = s_value_w;
        if (s_menu_factor > 1.0) {
            /* A grown list keeps the label whole: the value gets what's left
             * of the card beside it, at most 130 s x factor, and ends in "…"
             * past that. */
            lv_point_t lw, sw = { 0, 0 };
            lv_text_get_size(&lw, text, s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (sym) {
                lv_text_get_size(&sw, icon, s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            }
            int lead = img ? s_icon_px + s_icon_gap : sym ? sw.x + s_icon_gap : 0;
            int vgap = pr(0.6 * s_icon_gap) > 6 ? pr(0.6 * s_icon_gap) : 6;   /* label to value */
            int room = s_list_w - 2 * s_pad - lead - lw.x - vgap;
            max_w = room < max_w ? (room > 0 ? room : 0) : max_w;
            lv_obj_set_style_margin_left(v, vgap - s_icon_gap, 0);
        }
        lv_obj_set_style_max_width(v, max_w, 0);
        lv_obj_set_height(v, lv_font_get_line_height(s_font_value));   /* one line, "…" past it */
        lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
        *value_out = v;
    }
    center_row_caps(t, value_out ? *value_out : NULL, 0);
    if (cb) {
        lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, user);
    }
    return c;
}

static lv_obj_t *row(lv_obj_t *list, const char *icon, const char *text, lv_obj_t **value_out,
                     lv_event_cb_t cb, void *user)
{
    if (stacked_rows()) {
        return stacked_row(list, icon, false, 0, text, value_out, cb, user);
    }
    return row_with(list, icon, false, text, value_out, cb, user);
}

/* A row led by one of the standard icons rather than a symbol (without the
 * icon set, muse_home_ui.h: the font's symbol for it, as row() draws one). */
static lv_obj_t *icon_row_line(lv_obj_t *list, muse_icon_t icon, const char *text, lv_obj_t **value_out,
                               lv_event_cb_t cb, void *user)
{
#if MUSE_HOME_UI
    lv_obj_t *c = row_with(list, NULL, true, text, value_out, cb, user);
    lv_obj_t *img = muse_icon_create(c, icon, s_icon_px, COLOR_ACCENT);
    lv_obj_move_to_index(img, 0);
    center_row_caps(lv_obj_get_child(c, 1), value_out ? *value_out : NULL, s_icon_px);
    return c;
#else
    return row(list, muse_icon_symbol(icon), text, value_out, cb, user);
#endif
}

/* A Settings row led by an icon: stacked on stacked panels, else on one line. */
#if CONFIG_MUSE_CHARM_UI
/* A row's icon that the standard icons (muse_icons.h) don't have. */
static void set_charm_icon(lv_obj_t *row, const char *icon)
{
    lv_label_set_text(lv_obj_get_child(row, 0), icon);
}
#endif

static lv_obj_t *icon_row(lv_obj_t *list, muse_icon_t icon, const char *text, lv_obj_t **value_out,
                          lv_event_cb_t cb, void *user)
{
    if (stacked_rows()) {
#if MUSE_HOME_UI
        return stacked_row(list, NULL, true, icon, text, value_out, cb, user);
#else
        return stacked_row(list, muse_icon_symbol(icon), false, 0, text, value_out, cb, user);
#endif
    }
    return icon_row_line(list, icon, text, value_out, cb, user);
}

/* One of a list's choices: a row with a check mark, or Wear's RadioButton. set_check() marks it. */
static lv_obj_t *choice_row(lv_obj_t *list, const char *text, lv_obj_t **check_out, lv_event_cb_t cb, void *user)
{
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *c = card(list, true);
    lv_obj_t *t = label(c, s_font_label, COLOR_TEXT, text);
    lv_obj_set_flex_grow(t, 1);
    wraps(t, 1);
    *check_out = muse_charm_radio(c);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, user);
    return c;
#else
    lv_obj_t *c = row(list, NULL, text, check_out, cb, user);
    muse_theme_set_style_text_color(*check_out, lv_color_hex(COLOR_ACCENT), 0);
    return c;
#endif
}

static void set_check(lv_obj_t *check, bool on)
{
#if CONFIG_MUSE_CHARM_UI
    muse_charm_radio_set(check, on);
#else
    set_text(check, on ? LV_SYMBOL_OK : "");
#endif
}

static lv_obj_t *switch_row(lv_obj_t *list, const char *text, bool on, lv_event_cb_t cb)
{
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *wc = card(list, true);
    lv_obj_t *wt = label(wc, s_font_label, COLOR_TEXT, text);
    lv_obj_set_flex_grow(wt, 1);
    wraps(wt, 1);   /* its width: the flex grow's */
    lv_obj_t *wsw = lv_switch_create(wc);
    if (on) {
        lv_obj_add_state(wsw, LV_STATE_CHECKED);
    }
    muse_charm_switch(wc, wsw);
    lv_obj_add_event_cb(wsw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return wsw;
#endif
    lv_obj_t *c = card(list, false);
    lv_obj_t *t = label(c, stacked_rows() ? stacked_font(false) : s_font_label, COLOR_TEXT, text);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_t *sw = lv_switch_create(c);
    lv_obj_set_size(sw, 60, 32);
    if (stacked_rows()) {
        card_grows(c, 48);
        wraps(t, 1);   /* its width: the flex grow's */
        lv_obj_set_size(sw, 44, 24);
    }
    muse_theme_set_style_bg_color(sw, lv_color_hex(0x3a3358), LV_PART_MAIN);
    muse_theme_set_style_bg_color(sw, lv_color_hex(COLOR_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (on) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return sw;
}

static lv_obj_t *button(lv_obj_t *list, const char *text, uint32_t color, lv_event_cb_t cb, lv_obj_t **label_out)
{
#if CONFIG_MUSE_CHARM_UI
    /* Wear's button: the symbol it leads with as its icon, then its label. */
    size_t n;
    const char *icon = charm_symbol(text, &n);
    if (icon) {
        text += n;
        while (*text == ' ') {
            text++;
        }
    }
    lv_obj_t *wb = after_note(muse_charm_text_button(list, icon, T(text), color)), *wl = lv_obj_get_child(wb, -1);
    if (color == COLOR_ACCENT) lv_obj_set_style_text_color(wl, lv_color_hex(COLOR_TEXT), 0);
    if (cb) lv_obj_add_event_cb(wb, cb, LV_EVENT_CLICKED, NULL);
    if (label_out) {
        *label_out = wl;
    }
    return wb;
#endif
    lv_obj_t *b = card(list, true);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* A grown list (the millimeter minimums) sets its buttons at the label size. */
    lv_obj_t *l = label(b, stacked_rows()      ? stacked_font(false)
                           : s_menu_factor > 1.0 ? s_font_label
                                                 : &lv_font_montserrat_20,
                        color, text);
    if (stacked_rows()) {
        card_grows(b, 48);
        wraps(l, lv_pct(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (label_out) {
        *label_out = l;
    }
    return b;
}

/* Label + value on one line, slider below. */
static lv_obj_t *slider(lv_obj_t *list, const char *text, int lo, int hi, int value, lv_obj_t **value_out,
                        lv_event_cb_t cb)
{
#if CONFIG_MUSE_CHARM_UI
    /* The label and its value, then Wear's Slider: - and + in tenths, or each step of a short range. */
    lv_obj_t *head = lv_obj_create(list);
    lv_obj_remove_style_all(head);
    after_note(head);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(head, s_pad, 0);
    lv_obj_set_style_pad_top(head, muse_charm_px(8), 0);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    label(head, s_font_label, COLOR_TEXT, text);
    *value_out = label(head, s_font_value, COLOR_DIM, "");
    lv_obj_t *ws = muse_charm_slider(list, lo, hi, value, hi - lo <= 8 ? hi - lo : 10);
    lv_obj_add_event_cb(ws, cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(ws, cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(ws, cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(ws, cb, LV_EVENT_PRESS_LOST, NULL);
    return ws;
#endif
    lv_obj_t *c = lv_obj_create(list);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(c, 8, 0);
    lv_obj_set_style_pad_ver(c, 6, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);

    const lv_font_t *font = stacked_rows() ? &lv_font_montserrat_16 : &lv_font_montserrat_20;
    label(c, font, COLOR_TEXT, text);
    lv_obj_t *v = label(c, font, COLOR_ACCENT, "");
    lv_obj_align(v, LV_ALIGN_TOP_RIGHT, 0, 0);
    *value_out = v;

    lv_obj_t *s = lv_slider_create(c);
    lv_obj_set_width(s, lv_pct(94));
    lv_obj_set_height(s, 12);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 40);
    lv_slider_set_range(s, lo, hi);
    lv_slider_set_value(s, value, LV_ANIM_OFF);
    muse_theme_set_style_bg_color(s, lv_color_hex(0x2a2345), LV_PART_MAIN);
    muse_theme_set_style_bg_color(s, lv_color_hex(COLOR_ACCENT), LV_PART_INDICATOR);
    muse_theme_set_style_bg_color(s, lv_color_hex(COLOR_TEXT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 16);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s, cb, LV_EVENT_PRESS_LOST, NULL);

    lv_obj_t *spacer = lv_obj_create(c);   /* room below the slider */
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 1, 1);
    lv_obj_align(spacer, LV_ALIGN_TOP_LEFT, 0, 64);
    return s;
}

/* A column of rows inside the page's list, filled in later. */
static lv_obj_t *column(lv_obj_t *list)
{
    lv_obj_t *l = lv_obj_create(list);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
#if CONFIG_MUSE_CHARM_UI
    lv_obj_set_style_pad_row(l, lv_obj_get_style_pad_row(list, 0), 0);
#else
    lv_obj_set_style_pad_row(l, 10, 0);
#endif
    lv_obj_remove_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    return l;
}

/* Label and value, not tappable: on the charm plain text, as only what can be tapped has a button's look. */
static lv_obj_t *info_row(lv_obj_t *list, const char *text)
{
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *plain = lv_obj_create(list);
    lv_obj_remove_style_all(plain);
    lv_obj_remove_flag(plain, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(plain, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(plain, s_pad, 0);   /* where a button's label starts */
    lv_obj_set_style_pad_ver(plain, muse_charm_px(4), 0);
    lv_obj_set_flex_flow(plain, LV_FLEX_FLOW_COLUMN);
    wraps(label(plain, s_font_label, COLOR_TEXT, text), lv_pct(100));
    lv_obj_t *value = label(plain, s_font_value, COLOR_DIM, "");
    wraps(value, lv_pct(100));
    return after_note(plain), value;
#endif
    lv_obj_t *c = card(list, false);
    if (stacked_rows()) {
        /* The label, then the value on its own line under it, each the card's
         * width: nothing cut (a value too long for one line wraps). */
        lv_obj_set_height(c, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(c, 44, 0);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_ver(c, 6, 0);
        lv_obj_set_style_pad_row(c, 2, 0);
        lv_obj_t *t = label(c, stacked_font(true), COLOR_DIM, text);
        lv_obj_t *v = label(c, stacked_font(false), COLOR_TEXT, "");
        lv_obj_set_width(t, lv_pct(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(v, lv_pct(100));
        lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_WRAP);
        return v;
    }
    lv_obj_set_height(c, 44);
    /* One line each (DOTS wraps an auto-height label): the name at most 60 % of the card, ending in dots past it. */
    lv_obj_t *t = label(c, &lv_font_montserrat_16, COLOR_TEXT, text);
    lv_obj_set_style_max_width(t, lv_pct(60), 0);
    lv_obj_set_height(t, lv_font_get_line_height(lv_obj_get_style_text_font(t, 0)));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    /* The value takes what's left, right-aligned, and ends in dots when long. */
    lv_obj_t *v = label(c, &lv_font_montserrat_16, COLOR_ACCENT, "");
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_height(v, lv_font_get_line_height(lv_obj_get_style_text_font(v, 0)));
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    return v;
}

/* The Developer page's label and value: on a grown list (the millimeter
 * minimums) a card of the list's size with the label and value at the menu's
 * sizes, the value wrapping onto its own line under the label when the two
 * don't fit side by side (diagnostics are never cut); else an
 * info_row. */
static lv_obj_t *dev_row(lv_obj_t *list, const char *text)
{
    if (s_menu_factor <= 1.0) {
        return info_row(list, text);
    }
    lv_obj_t *c = card(list, false);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(c, s_row_h, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    int pad_v = (s_row_h - lv_font_get_line_height(s_font_label)) / 2;
    lv_obj_set_style_pad_ver(c, pad_v > 4 ? pad_v : 4, 0);
    lv_obj_set_style_pad_row(c, 4, 0);
    label(c, s_font_label, COLOR_TEXT, text);
    return label(c, s_font_value, COLOR_ACCENT, "");
}

/* ---- The firmware's last reset and restart ----
 * With CONFIG_MUSE_SETTINGS_RESTART_HOOKS the firmware defines both, in any of its files, and there are no defaults
 * here: a default would satisfy the link, and hooks in a file nothing else needs would be left out. Off, as on every
 * board here, these: */
#if !CONFIG_MUSE_SETTINGS_RESTART_HOOKS
/* Why the chip last reset, for About. */
static const char *reset_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "Power on";
    case ESP_RST_SW: return "Restart";
    case ESP_RST_PANIC: return "Crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_DEEPSLEEP: return "Wake from sleep";
    case ESP_RST_BROWNOUT: return "Low voltage";
    case ESP_RST_USB: return "USB";
    default: return "Other";
    }
}

const char *muse_settings_ui_last_reset(void)
{
    return reset_name(esp_reset_reason());
}

void muse_settings_ui_restart(void)
{
    muse_restart_soon(MUSE_RESTART_CONSOLE);   /* a planned restart, marked as one, off LVGL's stack */
}
#endif

/* ---------- navigation ---------- */

static void forget_controls(lv_obj_t *p);

static lv_obj_t *s_confirm_parent, *s_saved_row, *s_proxy_row, *s_proxy_type, *s_forget_row;
static lv_obj_t *s_add, *s_saved_page, *s_network, *s_advanced;
static const page_t WIFI, SAVED_NETWORKS, SLEEP, MUSE, BATTERY, SOUND, DEV;
static lv_obj_t *s_calibration;
#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_BOARD_WAVESHARE_S3_216 && CONFIG_MUSE_CHARM_UI
static lv_timer_t *s_level_timer;
#endif
static lv_obj_t *s_apps_page, *s_timeout, *s_rotation, *s_gestures, *s_account, *s_usage;
static lv_obj_t *s_rotation_row, *s_timeout_value, *s_rotation_value;
static lv_obj_t *s_character, *s_character_value, *s_character_list;
static int s_characters, s_character_checked;   /* as listed */
#if CONFIG_MUSE_AMBIENT
static const char *const STANDBY_NAMES[] = { "Off", "While Charging", "Always" };
static lv_obj_t *s_standby, *s_standby_value, *s_standby_checks[MUSE_STANDBY_COUNT], *s_standby_bright, *s_standby_bright_val;
#endif
#if CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_home_date, *s_date_time, *s_sync_from, *s_zones, *s_region, *s_picker, *s_system, *s_micp, *s_mic_row, *s_activity;
#if CONFIG_MUSE_CHARM_OTA
static lv_obj_t *s_update, *s_reset, *s_update_row, *s_reset_row;
#if CONFIG_MUSE_CHARM_TAILNET
static lv_obj_t *s_tailnet, *s_login, *s_home_tailnet, *s_tailnet_switch, *s_tailnet_status;
static lv_obj_t *s_tailnet_devices, *s_tailnet_networks, *s_tailnet_dns, *s_tailnet_expires, *s_tailnet_list, *s_tailnet_rows;
static lv_obj_t *s_tailnet_ip, *s_tailnet_relay, *s_tailnet_note, *s_sign_in, *s_sign_out, *s_login_code, *s_login_note;
#endif
static lv_obj_t *s_check, *s_check_label, *s_update_wifi, *s_install, *s_switch, *s_switch_label, *s_source;
static lv_obj_t *s_update_note, *s_update_build, *s_progress;
static lv_obj_t *s_custom_switch, *s_address_row, *s_address, *s_server_note, *s_reset_note;
#endif
#endif
#if CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_nap_page, *s_history_page;
#endif
static page_t s_network_page;
static char s_network_ssid[MUSE_SSID_MAX + 1];

static lv_obj_t **const s_pages[] = { &s_wifi, &s_muse, &s_ble, &s_sound, &s_sleep, &s_battery, &s_confirm, &s_text,
                                 &s_talk, &s_aboutp, &s_dev, &s_tests, &s_vib, &s_passp, &s_pass_lockp,
                                 &s_calibration, &s_apps_page, &s_timeout, &s_rotation, &s_gestures, &s_character, &s_account, &s_usage,
                                 &s_facep, &s_proxy, &s_add, &s_saved_page, &s_network, &s_advanced,
#if CONFIG_MUSE_AMBIENT
                                 &s_standby,
#endif
#if CONFIG_MUSE_CHARM_UI
                                 &s_date_time, &s_sync_from, &s_zones, &s_region, &s_picker, &s_system, &s_micp, &s_activity,
                                 &s_charging, &s_nap_page, &s_history_page,
#if CONFIG_MUSE_CHARM_OTA
                                 &s_update, &s_reset,
#if CONFIG_MUSE_CHARM_TAILNET
                                 &s_tailnet, &s_tailnet_list, &s_login,
#endif
#endif
#endif
#if CONFIG_MUSE_UI_THEME
                                 &s_appearance,
#endif
#if CONFIG_MUSE_AVATAR_SYNC
                                 &s_avatar,
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
                                 &s_weather, &s_weatherxm,
#endif
    };

/* The page with the mic gain and level meter: its own on the charm, else Sound. */
static lv_obj_t *mic_page(void)
{
    return CHARM_OR(s_micp, s_sound);
}

#if CONFIG_MUSE_APPS_NAV
static void activity_closed(void);
#endif

static void drop(lv_obj_t *p)
{
#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_BOARD_WAVESHARE_S3_216 && CONFIG_MUSE_CHARM_UI
    if (p == s_calibration) {
        lv_timer_delete(s_level_timer);
        s_level_timer = NULL;
    }
#endif
#if CONFIG_MUSE_APPS_NAV
    if (p == s_activity) activity_closed();
#endif
#if CONFIG_MUSE_CHARM_UI
    if (p == s_dev) muse_spk_dsp_set_gain(muse_settings_speech_gain());   /* closed within a drag */
#endif
    if (p == s_proxy) network_proxy_wipe(&s_proxy_edit, sizeof(s_proxy_edit));
    if (p == s_sleep) {
        muse_ui_preview_brightness(-1);   /* a brightness drag the page goes from under ends its preview too */
    }
    if (p == s_sound && s_vol_live) {   /* ...and a volume or mic gain drag is put back */
        muse_audio_set_volume(muse_settings_volume());
    }
    if (p == mic_page() && s_gain_live) {
        muse_audio_set_mic_gain(muse_audio_mic_gain());
    }
    if (p == s_sound) {
        s_vol_live = false;
    }
    if (p == mic_page()) {
        s_gain_live = false;
    }
    forget_controls(p);   /* the bench's named controls never point into a freed page */
    for (size_t i = 0; i < sizeof(s_pages) / sizeof(s_pages[0]); i++) {
        if (*s_pages[i] == p) {
            *s_pages[i] = NULL;
        }
    }
    lv_obj_delete_async(p);   /* we may be in one of its own events */
}

static void vib_leave(void);

/* Every sub-page built and kept under the one on show (Developer and Tests
 * under Vibration), freed on the way back to Settings. */
static void drop_all_but(lv_obj_t *keep)
{
    for (size_t i = 0; i < sizeof(s_pages) / sizeof(s_pages[0]); i++) {
        if (*s_pages[i] && *s_pages[i] != keep) {
            drop(*s_pages[i]);
        }
    }
}

static void show_from(lv_obj_t *p, muse_charm_move_t move)
{
    lv_obj_t *prev = s_current;
    if (prev == p) {
        return;
    }
    if (prev) {
        lv_obj_add_flag(prev, LV_OBJ_FLAG_HIDDEN);
    }
    if (prev && prev == mic_page()) {
        muse_voice_set_monitor(false);
    }
    if (prev && prev == s_vib) {
        vib_leave();   /* built on open, freed on leave: a test playing stops with it */
    }
    lv_obj_remove_flag(p, LV_OBJ_FLAG_HIDDEN);
    s_current = p;
    if (p == mic_page() && !muse_board->epaper && !screen_only()) {   /* as in the tick: no meter */
        muse_voice_set_monitor(true);
    }
    muse_ui_set_swipe_enabled(p == s_home);
    /* Home keeps nothing open; the text page returns to the page that opened
     * it; back from Vibration or Tests frees the page left. */
    if (p == s_home) {
        s_page = s_shortcut = NULL;
        drop_all_but(s_home);
    } else if (prev && prev != s_home && (prev == s_text || s_going_back)) {
        drop(prev);
    }
    muse_charm_slide_in(p, move);
}

/* A page opens from the right; the one under it comes back from the left. */
static void show(lv_obj_t *p)
{
    bool back = s_going_back || p == s_home || s_current == s_text;
    show_from(p, back ? MUSE_CHARM_BACK : MUSE_CHARM_OPEN);
}

#if CONFIG_MUSE_CHARM_UI
static bool owners_page(const page_t *page);
#endif

static void open_page(const page_t *page)
{
#if CONFIG_MUSE_CHARM_UI
    if (owners_page(page) && muse_passcode_guest_blocks()) return;
#endif
    if (!*page->obj) {
        page->build(s_tile);
    }
    show(*page->obj);
    s_page = page;
    muse_settings_ui_tick(true);   /* fill it in now, not at the next tick */
}

static void close_text(void);
#if CONFIG_MUSE_CHARM_UI
static void show_proxy_type(void);
#endif

static void go_back(void)
{
    s_going_back = true;   /* show() drops the page left */
    if (s_current == s_text) {
        close_text();
    } else if (s_current == s_confirm) {
        show(s_confirm_parent);
    } else if (s_current == s_proxy) {
#if CONFIG_MUSE_CHARM_UI
        show_proxy_type();
#endif
        show(s_network ? s_network : s_wifi);
#if CONFIG_MUSE_CHARM_UI
    } else if (s_page && s_page == s_shortcut && s_current == *s_page->obj) {
        muse_settings_ui_go_home();
        muse_ui_show_face();   /* and what it opened from, an app or the apps list, which is still under it */
#endif
    } else if (s_page && s_page->parent && s_current == *s_page->obj) {
        open_page(s_page->parent);
    } else if (s_current != s_home) {
        show(s_home);
    }
#if CONFIG_MUSE_CHARM_UI
    else {
        muse_ui_show_face();   /* back from Settings' own list: it closes, as an app does */
    }
#endif
    s_going_back = false;
}

static void on_nav(lv_event_t *e)
{
    open_page(lv_event_get_user_data(e));
}

static lv_obj_t *confirm_page(const char *title, const char *detail)
{
    lv_obj_t *list;
    s_confirm_parent = s_current;
    s_confirm = page(s_tile, title, true, &list);
#if CONFIG_MUSE_CHARM_UI
    lv_obj_set_style_pad_hor(lv_obj_get_child(list, 0), muse_charm_px(6), 0);
#endif
    if (detail) subtitle(list, detail);
    return list;
}

static void confirm_buttons(lv_obj_t *list, const char *action, uint32_t color, lv_event_cb_t accept)
{
#if CONFIG_MUSE_CHARM_UI
    lv_obj_set_style_pad_bottom(list, muse_charm_px(12), 0);   /* a dialog fits its screen: nothing to scroll */
#endif
    lv_obj_t *primary = button(list, action, color, accept, NULL);
#if CONFIG_MUSE_CHARM_UI
    muse_charm_main_button(primary, color == COLOR_ACCENT);
    if (lv_obj_get_index(primary) > 1) group(primary);   /* more than the header above it */
#else
    (void)primary;
#endif
    button(list, "Cancel", COLOR_TEXT, on_back, NULL);   /* last, as people expect it in a stack */
    show(s_confirm);
}

static void confirm_button(const char *title, const char *detail, const char *action, uint32_t color, lv_event_cb_t accept)
{
    confirm_buttons(confirm_page(title, detail), action, color, accept);
}

static void confirm_action(const char *title, const char *detail, const char *action, lv_event_cb_t accept)
{
    confirm_button(title, detail, action, COLOR_DANGER, accept);
}

#if CONFIG_MUSE_CHARM_UI
/* For what erases the charm: Cancel first, then a hold. */
static void confirm_erase(const char *title, const char *detail, void (*erase)(void))
{
    lv_obj_t *list = confirm_page(title, detail);
    lv_obj_set_style_pad_bottom(list, muse_charm_px(12), 0);
    button(list, "Cancel", COLOR_TEXT, on_back, NULL);
    muse_charm_hold_button(list, erase);
    show(s_confirm);
}
#endif

/* ---------- text entry ---------- */

/* Laid out for a 466 px screen; a smaller round one scales it about its centre. */
static int text_px(int v)
{
    return v * s_text_scale / 466;
}

static int text_y(int y)
{
    return muse_board->height / 2 + text_px(y - 233);
}

/* Flat screens the scaled layout doesn't fit (320x240, 240x320): the back
 * arrow and title in one row, the field below, the keyboard under it. */
#define TEXT_COMPACT_FIELD_Y 44
#define TEXT_COMPACT_FIELD_H 40

static bool text_compact(void)
{
    /* Otherwise the full keyboard's field would run under the back arrow (it
     * ends at y 76) or past the screen's sides. Keypad screens (under 2")
     * place their own field. */
    return !muse_board->round && muse_board->diagonal_in >= 2.0f &&
           (text_y(76) < 80 || text_px(300) > muse_board->width - 16);
}

static int text_field_h(void)
{
    return text_compact() ? TEXT_COMPACT_FIELD_H : text_px(48);
}

static int text_field_y(void)
{
    return text_compact() ? TEXT_COMPACT_FIELD_Y : text_y(76);
}

static int text_field_w(void)
{
    return text_compact() ? muse_board->width - 16 : text_px(300);
}

static void close_text(void)
{
    lv_textarea_set_text(s_text_ta, "");   /* don't leave secrets in the widget */
#if CONFIG_MUSE_APPS_ONLINE
    if (!s_text_back) {
        show_from(s_home, MUSE_CHARM_STAY);   /* the app that comes needs the memory of a slide's picture */
        muse_ui_close_panels(MUSE_CHARM_STAY);
        muse_app_view_home(s_text_app, false);
        return;
    }
#endif
    show(s_text_back);
}

static void on_text_ready(lv_event_t *e)
{
    (void)e;
    text_done_cb_t done = s_text_done;
    char *text = strdup(lv_textarea_get_text(s_text_ta));
    close_text();
    if (done && text) {
        done(text);
    }
    if (text) {
        mbedtls_platform_zeroize(text, strlen(text));
        free(text);
    }
}

#if CONFIG_MUSE_CHARM_UI
#define STAYS_OPEN_MS (5 * 60 * 1000)
static bool shows_code(void);

bool muse_settings_ui_stays_open(void)
{
    bool typing = s_current == s_text && s_text && lv_textarea_get_text(s_text_ta)[0];
    return (typing || shows_code()) && !muse_state_asleep() && lv_display_get_inactive_time(NULL) < STAYS_OPEN_MS;
}

/* The charm's text page, in dp (charm_text_page()). */
#define TEXT_TITLE_Y 10
#define TEXT_FIELD_Y 34
#define TEXT_FIELD_H 28
#define TEXT_KEYS_Y 68
#define TEXT_EDGE 5     /* the keys' margin at the screen's sides */
#define TEXT_BOTTOM 8   /* ...and at its bottom, clear of the glass's corners (40 dp on the Waveshare 2.16) */
#define TEXT_SHOW_W 36   /* the show button, inside the field's end */
#define TEXT_CLOSE_W 36  /* the close button, in the top left corner */
/* The show button's label while the password is masked, and while it shows. */
#define SHOW_LABEL(masked) ((masked) ? MUSE_CHARM_ICON_VISIBILITY : MUSE_CHARM_ICON_VISIBILITY_OFF)
#else
#define SHOW_LABEL(masked) T((masked) ? "Show" : "Hide")
#endif

static void on_text_show(lv_event_t *e)
{
    (void)e;
    bool pw = !lv_textarea_get_password_mode(s_text_ta);
    lv_textarea_set_password_mode(s_text_ta, pw);
    lv_label_set_text(lv_obj_get_child(s_text_show, 0), SHOW_LABEL(pw));
}

/* Beside the keyboard's field, a button to show a password. */
static void fit_show_button(bool password)
{
#if CONFIG_MUSE_CHARM_UI
    /* Inside the field, at its end. */
    lv_obj_set_style_pad_right(s_text_ta, muse_charm_px(password ? TEXT_SHOW_W : 14), 0);
    lv_label_set_text(lv_obj_get_child(s_text_show, 0), SHOW_LABEL(true));
    lv_obj_set_flag(s_text_show, LV_OBJ_FLAG_HIDDEN, !password);
    return;
#endif
    int w = text_field_w(), y = text_field_y(), show_w = 70, gap = 8;
    lv_obj_set_width(s_text_ta, password ? w - show_w - gap : w);
    lv_obj_align(s_text_ta, LV_ALIGN_TOP_MID, password ? -(show_w + gap) / 2 : 0, y);
    lv_obj_align(s_text_show, LV_ALIGN_TOP_MID, (w - show_w) / 2, y);
    lv_label_set_text(lv_obj_get_child(s_text_show, 0), SHOW_LABEL(true));
    if (password) {
        lv_obj_remove_flag(s_text_show, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_text_show, LV_OBJ_FLAG_HIDDEN);
    }
}

#if CONFIG_MUSE_CHARM_UI
/* Wear has no text field: the page in its parts. The title as a screen's, on one line; the field a pill as wide as a
 * list's buttons; the keyboard over the rest. The close button cancels, as a swipe right above the keys does (one on
 * the keys mustn't lose the text), and a tap in the field moves the cursor. */
static void charm_text_page(void)
{
    muse_charm_text(s_text_title, MUSE_CHARM_TITLE);
    lv_obj_set_style_text_color(s_text_title, lv_color_hex(MUSE_CHARM_ON_BACKGROUND), 0);
    single_line(s_text_title, muse_charm_list_width());
    lv_obj_align(s_text_title, LV_ALIGN_TOP_MID, 0, muse_charm_px(TEXT_TITLE_Y));
    lv_obj_t *close = lv_button_create(s_text);
    lv_obj_remove_style_all(close);
    lv_obj_set_size(close, muse_charm_px(TEXT_CLOSE_W), muse_charm_px(TEXT_FIELD_Y));
    lv_obj_set_ext_click_area(close, muse_charm_px(6));
    lv_obj_align(close, LV_ALIGN_TOP_LEFT, 0, muse_charm_px(2));
    lv_obj_center(muse_charm_icon(close, MUSE_CHARM_ICON_CLOSE, COLOR_DIM));
    lv_obj_add_event_cb(close, on_back, LV_EVENT_CLICKED, NULL);

    /* The text and the hint in one font, their capitals centred in the pill. */
    const lv_font_t *font = muse_charm_font(MUSE_CHARM_SECONDARY);
    int field_h = muse_charm_px(TEXT_FIELD_H), inner = field_h - 2 * lv_obj_get_style_border_width(s_text_ta, 0);
    int line = lv_font_get_line_height(font), ink_top = muse_type_ink_top(font, 'H');
    int caps = line - font->base_line - ink_top;
    int pad_top = (inner - caps) / 2 - ink_top;
    lv_obj_set_size(s_text_ta, muse_charm_list_width(), field_h);
    lv_obj_align(s_text_ta, LV_ALIGN_TOP_MID, 0, muse_charm_px(TEXT_FIELD_Y));
    lv_obj_set_style_text_font(s_text_ta, font, 0);
    lv_obj_set_style_text_font(s_text_ta, font, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_top(s_text_ta, pad_top, 0);
    lv_obj_set_style_pad_bottom(s_text_ta, inner - pad_top - line, 0);
    lv_obj_set_style_pad_left(s_text_ta, muse_charm_px(14), 0);
    lv_obj_set_style_radius(s_text_ta, LV_RADIUS_CIRCLE, 0);

    s_text_show = lv_button_create(s_text);
    lv_obj_remove_style_all(s_text_show);
    lv_obj_set_size(s_text_show, muse_charm_px(TEXT_SHOW_W), field_h);
    lv_obj_set_ext_click_area(s_text_show, muse_charm_px(6));
    lv_obj_align(s_text_show, LV_ALIGN_TOP_RIGHT, -(muse_board->width - muse_charm_list_width()) / 2,
                 muse_charm_px(TEXT_FIELD_Y));
    lv_obj_center(muse_charm_icon(s_text_show, SHOW_LABEL(true), COLOR_DIM));
    lv_obj_add_event_cb(s_text_show, on_text_show, LV_EVENT_CLICKED, NULL);

    s_text_kb = muse_charm_keyboard(s_text);
    lv_obj_set_size(s_text_kb, muse_board->width - 2 * muse_charm_px(TEXT_EDGE),
                    muse_board->height - muse_charm_px(TEXT_KEYS_Y + TEXT_BOTTOM));
    lv_obj_align(s_text_kb, LV_ALIGN_TOP_MID, 0, muse_charm_px(TEXT_KEYS_Y));
    lv_obj_remove_flag(s_text_kb, LV_OBJ_FLAG_GESTURE_BUBBLE);   /* a sloppy swipe mustn't lose the text */
    lv_keyboard_set_textarea(s_text_kb, s_text_ta);
    lv_obj_add_event_cb(s_text_kb, on_text_ready, LV_EVENT_READY, NULL);
}
#else
static void on_text_cancel(lv_event_t *e)
{
    (void)e;
    close_text();
}

static void build_keyboard(void)
{
    s_text_show = lv_button_create(s_text);
    lv_obj_remove_style_all(s_text_show);
    lv_obj_set_size(s_text_show, 70, text_field_h());
    lv_obj_set_style_radius(s_text_show, 14, 0);
    lv_obj_set_style_bg_opa(s_text_show, LV_OPA_COVER, 0);
    muse_theme_set_style_bg_color(s_text_show, lv_color_hex(COLOR_CARD), 0);
    lv_obj_add_event_cb(s_text_show, on_text_show, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(s_text_show, settings_font(&lv_font_montserrat_16), COLOR_TEXT, "Show"));

    /* Inside the circle, or across the rest of the screen. */
    s_text_kb = lv_keyboard_create(s_text);
    int y = text_compact() ? TEXT_COMPACT_FIELD_Y + TEXT_COMPACT_FIELD_H + 6 : text_y(136);
    if (muse_board->round) {
        lv_obj_set_size(s_text_kb, text_px(384), text_px(206));
    } else {
        int w = muse_board->width - 16;
        int h = muse_board->height - y - 8;
        lv_obj_set_size(s_text_kb, w, LV_MIN(h, w * 206 / 384));
    }
    lv_obj_align(s_text_kb, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_bg_opa(s_text_kb, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_text_kb, 2, 0);
    lv_obj_set_style_pad_gap(s_text_kb, 4, 0);
    lv_obj_set_style_text_font(s_text_kb, settings_font(&lv_font_montserrat_20), LV_PART_ITEMS);
    muse_theme_set_style_bg_color(s_text_kb, lv_color_hex(COLOR_CARD), LV_PART_ITEMS);
    muse_theme_set_style_text_color(s_text_kb, lv_color_hex(COLOR_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_radius(s_text_kb, 8, LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_text_kb, 0, LV_PART_ITEMS);
    lv_obj_remove_flag(s_text_kb, LV_OBJ_FLAG_GESTURE_BUBBLE);   /* a sloppy swipe mustn't lose the text */
    lv_keyboard_set_textarea(s_text_kb, s_text_ta);
    lv_obj_add_event_cb(s_text_kb, on_text_ready, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_text_kb, on_text_cancel, LV_EVENT_CANCEL, NULL);
}
#endif

/* The text page's back arrow (it has a field, not a title, at the top). */
static lv_obj_t *back_button(lv_obj_t *p)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_remove_style_all(b);
    if (wide_layout()) {
        lv_obj_set_size(b, 72, 64);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 24, 12);
    } else {
        lv_obj_set_size(b, 56, 48);
        lv_obj_align(b, LV_ALIGN_TOP_MID, -112, 28);
    }
    lv_obj_add_event_cb(b, on_back, LV_EVENT_CLICKED, NULL);
    lv_obj_t *arrow = label(b, wide_layout() ? &lv_font_montserrat_28 : &lv_font_montserrat_20,
                            COLOR_ACCENT, LV_SYMBOL_LEFT);
    lv_obj_center(arrow);
    return b;
}

static void build_text_page(lv_obj_t *tile)
{
    s_text = lv_obj_create(tile);
    lv_obj_remove_style_all(s_text);
    lv_obj_set_size(s_text, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_text, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_text, LV_OBJ_FLAG_HIDDEN);
    catch_swipes(s_text);
    lv_obj_t *back = back_button(s_text);

    /* Between the back arrow and its mirror image. */
    s_text_title = label(s_text, settings_font(&lv_font_montserrat_20), COLOR_ACCENT, "");
    lv_obj_set_width(s_text_title, 150);
    lv_obj_set_style_text_align(s_text_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_text_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s_text_title, LV_ALIGN_TOP_MID, 0, 40);

    const lv_font_t *font = &lv_font_montserrat_20;
    const lv_font_t *display_font = settings_font(font);
    int h = text_field_h(), border = 2;
    int pad = (h - 2 * border - lv_font_get_line_height(display_font)) / 2;
    s_text_ta = lv_textarea_create(s_text);
    lv_textarea_set_one_line(s_text_ta, true);
    lv_obj_set_size(s_text_ta, text_field_w(), h);
    lv_obj_set_style_text_font(s_text_ta, display_font, 0);
    lv_obj_set_style_pad_ver(s_text_ta, pad > 0 ? pad : 0, 0);
    lv_obj_set_style_pad_hor(s_text_ta, 14, 0);
    muse_theme_set_style_bg_color(s_text_ta, lv_color_hex(COLOR_CARD), 0);
    muse_theme_set_style_text_color(s_text_ta, lv_color_hex(COLOR_TEXT), 0);
    muse_theme_set_style_border_color(s_text_ta, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(s_text_ta, border, 0);
    lv_obj_set_style_radius(s_text_ta, 14, 0);
    if (wide_layout()) {
        /* Large panels keep a steady cursor. */
        lv_obj_set_style_anim_duration(s_text_ta, 0, LV_PART_CURSOR | LV_STATE_FOCUSED);
    }
    lv_obj_set_style_text_font(s_text_ta, settings_font(&lv_font_montserrat_16), LV_PART_TEXTAREA_PLACEHOLDER);
    muse_theme_set_style_text_color(s_text_ta, lv_color_hex(COLOR_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_state(s_text_ta, LV_STATE_FOCUSED);
    if (muse_board->epaper) {
        /* The theme blinks the cursor every 400 ms, and an e-paper panel
         * refreshes only once the screen has stopped changing. */
        lv_obj_set_style_anim_duration(s_text_ta, 0, LV_PART_CURSOR);
    }
    lv_obj_align(s_text_ta, LV_ALIGN_TOP_MID, 0, text_field_y());
    if (text_compact()) {
        lv_obj_set_size(back, 48, TEXT_COMPACT_FIELD_H);
        lv_obj_align(back, LV_ALIGN_TOP_LEFT, 4, 0);
        single_line(s_text_title, muse_board->width - 120);   /* a long SSID mustn't wrap onto the field */
        lv_obj_align(s_text_title, LV_ALIGN_TOP_MID, 0, 10);
    }

    /* A full keyboard's keys are too small to hit on a screen under 2", or a narrow one. */
    if (muse_board->diagonal_in >= 2.0f && !narrow_panel()) {
#if CONFIG_MUSE_CHARM_UI
        lv_obj_add_flag(back, LV_OBJ_FLAG_HIDDEN);
        charm_text_page();
#else
        build_keyboard();
#endif
        return;
    }

    /* The keys out to the screen's edges, and the rest squeezed in above them:
     * the back arrow beside the field, the title over both. */
    int top = text_y(98);
    if (narrow_panel()) {
        /* Portrait panels need a header inside the screen, not the round layout. */
        lv_obj_set_style_text_font(s_text_title, settings_font(&lv_font_montserrat_16), 0);
        single_line(s_text_title, muse_board->width - 16);
        lv_obj_align(s_text_title, LV_ALIGN_TOP_MID, 0, 8);
        lv_obj_set_width(s_text_ta, muse_board->width - 60);
        lv_obj_align(s_text_ta, LV_ALIGN_TOP_RIGHT, -4, 36);
        lv_obj_set_size(back, 48, h);
        lv_obj_align(back, LV_ALIGN_TOP_LEFT, 4, 36);
        top = 92;
    } else {
        lv_obj_align(s_text_title, LV_ALIGN_TOP_MID, 0, text_y(16));
        lv_obj_set_width(s_text_title, text_px(180));
        lv_obj_set_width(s_text_ta, text_px(224));
        lv_obj_align(s_text_ta, LV_ALIGN_TOP_MID, 0, text_y(44));
        lv_obj_set_size(back, text_px(48), h);
        lv_obj_align(back, LV_ALIGN_TOP_MID, -text_px(140), text_y(44));
    }
    s_text_kp = muse_keypad_create(s_text, s_text_ta, muse_board->round);
    lv_obj_set_size(s_text_kp, muse_board->width, muse_board->height - top);
    lv_obj_align(s_text_kp, LV_ALIGN_TOP_MID, 0, top);
    if (muse_board->round) {
        /* Lifts the bottom row's labels inside the circle. The button matrix
         * stretches edge keys' taps over padding up to LV_DPI_DEF / 10, and not
         * at all over more, so this much keeps them reaching the edge. */
        lv_obj_set_style_pad_bottom(s_text_kp, LV_DPI_DEF / 10, 0);
    }
    lv_obj_add_event_cb(s_text_kp, on_text_ready, LV_EVENT_READY, NULL);
}

/* The hint shows in the empty field, so keep it short. */
static void open_text(const char *title, const char *initial, bool password, int max_len, const char *hint,
                      text_done_cb_t done, lv_obj_t *back)
{
    if (!s_text) {
        build_text_page(s_tile);
    }
    set_text(s_text_title, title);
    lv_textarea_set_accepted_chars(s_text_ta, NULL);
    lv_textarea_set_max_length(s_text_ta, max_len);
    lv_textarea_set_password_mode(s_text_ta, password);
    lv_textarea_set_text(s_text_ta, initial ? initial : "");
    lv_textarea_set_placeholder_text(s_text_ta, hint ? T(hint) : "");
    if (s_text_kp) {
        muse_keypad_reset(s_text_kp, password);
    } else {
#if CONFIG_MUSE_CHARM_UI
        muse_charm_keyboard_start(s_text_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
#else
        lv_keyboard_set_mode(s_text_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
#endif
        fit_show_button(password);
    }
    s_text_done = done;
    s_text_back = back;
    show(s_text);
}

#if CONFIG_MUSE_APPS_ONLINE
static void usage_server_done(const char *address)
{
    muse_settings_set_usage_server(address);
}

void muse_settings_ui_ask_usage_server(const char *app)
{
    char address[MUSE_USAGE_SERVER_CAP];
    muse_settings_usage_server(address);
    strlcpy(s_text_app, app, sizeof(s_text_app));
    open_text("Computer Address", address, false, sizeof(address) - 1, "192.168.1.2", usage_server_done, NULL);
    muse_charm_keyboard_start(s_text_kb, LV_KEYBOARD_MODE_SPECIAL);   /* digits first */
}

void muse_settings_ui_ask_name(const char *app, const char *title, const char *name, int max_len, void (*done)(const char *name))
{
    strlcpy(s_text_app, app, sizeof(s_text_app));
    open_text(title, name, false, max_len, NULL, done, NULL);
    lv_textarea_set_accepted_chars(s_text_ta, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 !#$%&'()+,-.;=@[]^_`{}~");
}
#endif

/* ---------- Wi-Fi ---------- */

/* Where a network is picked, and typing its password ends. */
#if CONFIG_MUSE_CHARM_UI
#define PICKED_ON s_current   /* the networks, or the details of one */
#else
#define PICKED_ON s_add
#endif

static const char *const MONTHS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                      "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

static void on_wifi_sw(lv_event_t *e)
{
    muse_settings_set_wifi_on(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void on_wifi_scan(lv_event_t *e)
{
    (void)e;
    muse_wifi_scan();
}

#if CONFIG_MUSE_CHARM_UI
#define WPA_PASS_MIN 8

static int s_aps_n;   /* the networks in s_aps, as listed */

static const muse_wifi_ap_t *heard(const char *ssid)
{
    for (int i = 0; i < s_aps_n; i++) {
        if (!strcmp(s_aps[i].ssid, ssid)) return &s_aps[i];
    }
    return NULL;
}

/* Back to the networks, where a join shows its progress. Pages left open under them would show old networks. */
static void show_networks(void)
{
    if (s_current == s_wifi) return;
    s_going_back = true;
    open_page(&WIFI);
    s_going_back = false;
    drop_all_but(s_wifi);
}
#endif

static void on_wifi_pass(const char *pass)
{
#if CONFIG_MUSE_CHARM_UI
    const muse_wifi_ap_t *ap = heard(s_join_ssid);
    if (ap && !ap->enterprise && pass[0] && strlen(pass) < WPA_PASS_MIN) {
        open_text(s_join_ssid, "", true, MUSE_PASS_MAX, "8 or more characters", on_wifi_pass, s_current);
        return;
    }
#endif
    muse_settings_set_wifi(s_join_ssid, pass);
#if CONFIG_MUSE_CHARM_UI
    show_networks();
#endif
}

static const muse_wifi_saved_t *saved_net(const char *ssid)
{
    for (int i = 0; i < s_saved_n; i++) {
        if (!strcmp(s_saved[i].ssid, ssid)) {
            return &s_saved[i];
        }
    }
    return NULL;
}

static bool is_saved(const char *ssid) { return saved_net(ssid); }

#if CONFIG_MUSE_ENTERPRISE_WIFI
/* An enterprise network: a username and a password, then its server's certificate to check before the password goes. */
static EXT_RAM_BSS_ATTR char s_join_username[MUSE_WIFI_USER_MAX + 1];
static EXT_RAM_BSS_ATTR muse_wifi_cert_t s_cert;   /* as shown */
static bool s_signing_in;                          /* its certificate opens by itself, once */

static void on_enterprise_pass(const char *pass)
{
    s_signing_in = true;
    muse_wifi_sign_in(s_join_ssid, s_join_username, pass);
    show_networks();
}

static void on_enterprise_username(const char *username)
{
    if (!username[0]) {
        return;
    }
    strlcpy(s_join_username, username, sizeof(s_join_username));
    open_text(s_join_ssid, "", true, MUSE_PASS_MAX, "Password", on_enterprise_pass, PICKED_ON);
}

static void trust_network(lv_event_t *e)
{
    (void)e;
    muse_wifi_trust(&s_cert);
    go_back();
}

static bool open_certificate(void)
{
    if (!muse_wifi_untrusted(&s_cert)) {
        return false;
    }
    char text[MUSE_WIFI_SHA256_LEN / 4 * 5 + 1] = "";
    for (int i = 0; i < MUSE_WIFI_SHA256_LEN; i += 4) {
        snprintf(text + i / 4 * 5, 6, "%.4s ", s_cert.sha256 + i);
    }
    lv_obj_t *list = confirm_page("Trust Network?", s_cert.ssid);
    set_text(info_row(list, s_cert.ca ? "CA Fingerprint" : "Server Fingerprint"), text);
    set_text(info_row(list, "Server"), s_cert.server);
    set_text(info_row(list, "Issued By"), s_cert.issuer);
    snprintf(text, sizeof(text), "%s %d, %d", MONTHS[(s_cert.month + 11) % 12], s_cert.day, s_cert.year);
    set_text(info_row(list, "Expires"), text);
    confirm_buttons(list, "Trust", COLOR_ACCENT, trust_network);
    return true;
}

static void on_certificate(lv_event_t *e)
{
    (void)e;
    open_certificate();
}
#endif

#if !CONFIG_MUSE_CHARM_UI
/* A saved network asks again too, in case its password changed. */
static void on_wifi_ap(lv_event_t *e)
{
    const muse_wifi_ap_t *ap = &s_aps[(int)(intptr_t)lv_event_get_user_data(e)];
    strlcpy(s_join_ssid, ap->ssid, sizeof(s_join_ssid));
    if (ap->secure) {
        open_text(ap->ssid, "", true, MUSE_PASS_MAX, "Password", on_wifi_pass, s_add);
    } else {
        muse_settings_set_wifi(s_join_ssid, "");
    }
}
#endif

static void on_other_ssid(const char *ssid)
{
    if (!ssid[0]) {
        return;
    }
    strlcpy(s_join_ssid, ssid, sizeof(s_join_ssid));
    open_text(ssid, "", true, MUSE_PASS_MAX, "Empty if it's open", on_wifi_pass, PICKED_ON);
}

static void on_wifi_other(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    open_text(CHARM_OR("Add Network", "Other Network"), "", false, MUSE_SSID_MAX, "Network name", on_other_ssid, PICKED_ON);
}

static void build_network(lv_obj_t *tile);

static void open_network(const char *ssid)
{
    if (muse_passcode_guest_blocks()) return;
    strlcpy(s_network_ssid, ssid, sizeof(s_network_ssid));
    s_network_page = (page_t){ &s_network, build_network, s_page };
    open_page(&s_network_page);
}

static void on_wifi_saved(lv_event_t *e)
{
    open_network(s_saved[(intptr_t)lv_event_get_user_data(e)].ssid);
}

#if !CONFIG_MUSE_CHARM_UI
static void on_connected(lv_event_t *e)
{
    (void)e;
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    if (w.state == MUSE_WIFI_CONNECTED) open_network(w.ssid);
}
#endif

static void forget_network(lv_event_t *e)
{
    (void)e;
    muse_wifi_forget(s_network_ssid);
    go_back();
    go_back();
}

static void on_forget(lv_event_t *e)
{
    (void)e;
    confirm_action("Forget Network?", s_network_ssid, "Forget", forget_network);
}

static void on_password(lv_event_t *e)
{
    (void)e;
    strlcpy(s_join_ssid, s_network_ssid, sizeof(s_join_ssid));
    open_text(s_join_ssid, "", true, MUSE_PASS_MAX, "Password", on_wifi_pass, s_network);
}

static bool same_saved(const muse_wifi_saved_t *a, int n)
{
    if (n != s_saved_n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (strcmp(a[i].ssid, s_saved[i].ssid) || a[i].hidden != s_saved[i].hidden || a[i].open != s_saved[i].open) {
            return false;
        }
    }
    return true;
}

/* A proxy belongs to the selected remembered network. Saving uses Link's
 * internal-stack keeper, just as the Wi-Fi credential editor does. */
static void proxy_host_done(const char *text) { strlcpy(s_proxy_edit.host, text, sizeof(s_proxy_edit.host)); }
static void proxy_user_done(const char *text) { strlcpy(s_proxy_edit.username, text, sizeof(s_proxy_edit.username)); }
static void proxy_pass_done(const char *text) { strlcpy(s_proxy_edit.password, text, sizeof(s_proxy_edit.password)); }
static void proxy_port_done(const char *text) {
    char *end;
    long port = strtol(text, &end, 10);
    s_proxy_edit.port = *text && !*end && port > 0 && port <= 65535 ? port : 0;
}

#if CONFIG_MUSE_CHARM_UI
#define PROXY_MODES 3
static lv_obj_t *s_proxy_checks[PROXY_MODES], *s_proxy_fields;

static void tick_proxy(void);

static void on_proxy_mode(lv_event_t *e)
{
    s_proxy_edit.type = (intptr_t)lv_event_get_user_data(e);
    tick_proxy();
}
#else
static void on_proxy_mode(lv_event_t *e) {
    (void)e;
    s_proxy_edit.type = s_proxy_edit.type == NETWORK_PROXY_OFF ? NETWORK_PROXY_HTTP
                       : s_proxy_edit.type == NETWORK_PROXY_HTTP ? NETWORK_PROXY_SOCKS5 : NETWORK_PROXY_OFF;
    if (s_proxy_edit.type == NETWORK_PROXY_OFF) network_proxy_wipe(&s_proxy_edit, sizeof(s_proxy_edit));
}
#endif

static void on_proxy_field(lv_event_t *e) {
    int field = (int)(intptr_t)lv_event_get_user_data(e);
    char port[6];
    snprintf(port, sizeof(port), "%u", s_proxy_edit.port);
    if (field == 0) open_text("Proxy Server", s_proxy_edit.host, false, NETWORK_PROXY_HOST_MAX, "Host name or IP", proxy_host_done, s_proxy);
    if (field == 1) open_text("Proxy Port", port, false, 5, "1-65535", proxy_port_done, s_proxy);
    if (field == 2) open_text("Proxy Username", s_proxy_edit.username, false, NETWORK_PROXY_AUTH_MAX, "Optional", proxy_user_done, s_proxy);
    if (field == 3) open_text("Proxy Password", s_proxy_edit.password, true, NETWORK_PROXY_AUTH_MAX, "Optional", proxy_pass_done, s_proxy);
}

static void on_proxy_save(lv_event_t *e) {
    (void)e;
    if (s_proxy_edit.type == NETWORK_PROXY_OFF) network_proxy_wipe(&s_proxy_edit, sizeof(s_proxy_edit));
    if (!network_proxy_valid(&s_proxy_edit)) {
        set_text(s_proxy_status, "Check server, port and authentication");
        return;
    }
    s_proxy_saving = muse_link_wifi_proxy_set(s_proxy_ssid, &s_proxy_edit);
    set_text(s_proxy_status, s_proxy_saving ? "Saving..." : "Check the network and try again.");
}

static void on_wifi_proxy(lv_event_t *e) {
    (void)e;
    strlcpy(s_proxy_ssid, s_network_ssid, sizeof(s_proxy_ssid));
    muse_link_wifi_proxy_get(s_proxy_ssid, &s_proxy_edit);
    s_proxy_saving = false;
    lv_obj_t *list;
    s_proxy = page(s_tile, "Proxy", true, &list);
#if CONFIG_MUSE_CHARM_UI
    subtitle(list, s_proxy_ssid);
    static const char *const MODES[PROXY_MODES] = { [NETWORK_PROXY_OFF] = "Off", [NETWORK_PROXY_HTTP] = "HTTP", [NETWORK_PROXY_SOCKS5] = "SOCKS5" };
    for (int i = 0; i < PROXY_MODES; i++) choice_row(list, MODES[i], &s_proxy_checks[i], on_proxy_mode, (void *)(intptr_t)i);
    lv_obj_t *fields = s_proxy_fields = column(list);
    group(fields);
#else
    note(list, s_proxy_ssid);
    row(list, NULL, "Mode", &s_proxy_mode, on_proxy_mode, NULL);
    lv_obj_t *fields = list;
#endif
    row(fields, NULL, "Server", &s_proxy_host, on_proxy_field, (void *)0);
    row(fields, NULL, "Port", &s_proxy_port, on_proxy_field, (void *)1);
    row(fields, NULL, "Username", &s_proxy_user, on_proxy_field, (void *)2);
    row(fields, NULL, "Password", &s_proxy_pass, on_proxy_field, (void *)3);
    lv_obj_t *save = button(list, "Save", COLOR_ACCENT, on_proxy_save, NULL);
    group(save);
    s_proxy_status = note(list, "Local connections bypass the proxy.");
#if CONFIG_MUSE_CHARM_UI
    muse_charm_main_button(save, true);
    tick_proxy();
#endif
    show(s_proxy);
}

static void tick_proxy(void) {
#if CONFIG_MUSE_CHARM_UI
    for (int i = 0; i < PROXY_MODES; i++) set_check(s_proxy_checks[i], (int)s_proxy_edit.type == i);
    lv_obj_set_hidden(s_proxy_fields, s_proxy_edit.type == NETWORK_PROXY_OFF);
#else
    const char *mode = s_proxy_edit.type == NETWORK_PROXY_OFF ? "Off"
        : s_proxy_edit.type == NETWORK_PROXY_HTTP ? "Manual: HTTP CONNECT"
        : s_proxy_edit.type == NETWORK_PROXY_SOCKS5 ? "Manual: SOCKS5" : "Invalid; select mode";
    set_text(s_proxy_mode, mode);
#endif
    char port[6];
    snprintf(port, sizeof(port), "%u", s_proxy_edit.port);
    set_text(s_proxy_host, s_proxy_edit.host);
    set_text(s_proxy_port, s_proxy_edit.port ? port : "");
    set_text(s_proxy_user, s_proxy_edit.username);
    set_text(s_proxy_pass, s_proxy_edit.password[0] ? "********" : "");
    if (s_proxy_saving) {
        network_proxy_config_t check;
        int state = muse_link_wifi_proxy_get(s_proxy_ssid, &check);
        network_proxy_wipe(&check, sizeof(check));
        if (state != 1) {
            s_proxy_saving = false;
            set_text(s_proxy_status, state == 0 ? "Saved" : "Couldn't save. Try again.");
        }
    }
}

#if CONFIG_MUSE_CHARM_UI
static int s_net_n = -1;   /* the Wi-Fi page's networks as listed (below); -1: list them again */
static lv_obj_t *wifi_signal_icon(lv_obj_t *row, int rssi);
#endif

static void rebuild_saved_list(void)
{
    muse_wifi_saved_t saved[MUSE_WIFI_SAVED_MAX];
    int n = muse_wifi_saved(saved, MUSE_WIFI_SAVED_MAX);
    if (same_saved(saved, n)) {
        return;
    }
    memcpy(s_saved, saved, n * sizeof(saved[0]));
    s_saved_n = n;
#if CONFIG_MUSE_CHARM_UI
    s_net_n = -1;   /* the Wi-Fi page lists them too */
#endif

    lv_obj_clean(s_wifi_saved);
    if (!n) note(s_wifi_saved, CHARM_OR("No known networks", "No saved networks"));
    for (int i = 0; i < n; i++) {
#if CONFIG_MUSE_CHARM_UI
        lv_obj_t *known = row(s_wifi_saved, NULL, saved[i].ssid, &s_saved_vals[i], on_wifi_saved, (void *)(intptr_t)i);
        const muse_wifi_ap_t *ap = heard(saved[i].ssid);
        if (ap) wifi_signal_icon(known, ap->rssi);
#else
        row(s_wifi_saved, LV_SYMBOL_WIFI, saved[i].ssid, &s_saved_vals[i], on_wifi_saved, (void *)(intptr_t)i);
#endif
    }
}

static void tick_saved_list(const muse_wifi_status_t *w)
{
    for (int i = 0; i < s_saved_n; i++) {
        const char *text = "";
        uint32_t color = COLOR_DIM;
        if (w->state == MUSE_WIFI_CONNECTED && !strcmp(w->ssid, s_saved[i].ssid)) {
            text = "Connected";
            color = CHARM_OR(COLOR_DIM, COLOR_OK);
        } else if (s_saved[i].hidden) {
            text = "Hidden";
        }
        set_text(s_saved_vals[i], text);
        muse_theme_set_style_text_color(s_saved_vals[i], lv_color_hex(color), 0);
#if CONFIG_MUSE_CHARM_UI
        lv_obj_set_state(row_card(s_saved_vals[i]), LV_STATE_CHECKED, !strcmp(text, "Connected"));
#endif
    }
}

#if CONFIG_MUSE_CHARM_UI
/* ---------- Wi-Fi signal: iOS's bars, or dBm after a tap on them ---------- */

#define SIGNAL_TARGET 48   /* dp: the bars' own tap target, apart from their row's: the icon and its extended area */
static const char ROW_SIGNAL[] = "row signal";
static bool s_signal_dbm;   /* every signal on the page as dBm; a page built afresh shows bars */

static void signal_mode(lv_obj_t *box)
{
    lv_obj_t *bars = lv_obj_get_child(box, 0), *dbm = lv_obj_get_child(box, 1);
    if (s_signal_dbm != lv_obj_has_flag(bars, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(bars, LV_OBJ_FLAG_HIDDEN, s_signal_dbm);
        lv_obj_set_flag(dbm, LV_OBJ_FLAG_HIDDEN, !s_signal_dbm);
    }
}

static void signals_mode(lv_obj_t *obj)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *c = lv_obj_get_child(obj, i);
        if (lv_obj_get_user_data(c) == (void *)ROW_SIGNAL) {
            signal_mode(c);
        } else {
            signals_mode(c);
        }
    }
}

static void on_signal(lv_event_t *e)
{
    (void)e;
    s_signal_dbm = !s_signal_dbm;
    signals_mode(s_current);
}

static void signal_set(lv_obj_t *box, int rssi)
{
    muse_charm_wifi_bars_set(lv_obj_get_child(box, 0), muse_charm_wifi_level(rssi));
    set_val(lv_obj_get_child(box, 1), "%d\ndBm", rssi);   /* two short lines: about the bars' width */
    signal_mode(box);
}

/* A network's signal at its row's end. */
static lv_obj_t *wifi_signal_icon(lv_obj_t *row, int rssi)
{
    lv_obj_t *box = lv_obj_create(row);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_ext_click_area(box, muse_charm_px(SIGNAL_TARGET - MUSE_CHARM_ICON) / 2);
    lv_obj_set_user_data(box, (void *)ROW_SIGNAL);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, on_signal, LV_EVENT_SHORT_CLICKED, NULL);
    muse_charm_wifi_bars(box, muse_charm_icon_font(), MUSE_CHARM_ON_SURFACE);
    lv_obj_t *dbm = label(box, muse_charm_font(MUSE_CHARM_BODY), COLOR_DIM, "");
    lv_obj_set_style_text_align(dbm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(dbm, LV_OBJ_FLAG_HIDDEN);
    signal_set(box, rssi);
    return box;
}

/* ---------- the networks on the Wi-Fi page: the one in use, the known ones, the others ---------- */

#define SEARCH_MS 5000   /* the last scan's networks show if a new one takes longer */
/* What a row names: an index into s_aps, then into s_saved, then one of these. */
enum { NET_SAVED = MAX_APS, NET_TOP = NET_SAVED + MUSE_WIFI_SAVED_MAX, NET_EXTRA, NETS };

typedef struct {
    lv_obj_t *card, *text, *signal;
    uint8_t net;
} net_row_t;

EXT_RAM_BSS_ATTR static net_row_t s_nets[NETS];
EXT_RAM_BSS_ATTR static char s_top[MUSE_SSID_MAX + 1];     /* the network in use, or being joined as the page opened */
EXT_RAM_BSS_ATTR static char s_extra[MUSE_SSID_MAX + 1];   /* one picked that no scan or saved network shows */
static bool s_searching;                                   /* no scan since the page opened */
static uint32_t s_search_start;

static const char *net_name(int net)
{
    return net == NET_TOP ? s_top : net == NET_EXTRA ? s_extra : net >= NET_SAVED ? s_saved[net - NET_SAVED].ssid : s_aps[net].ssid;
}

/* A known network with its stored password, unless that was just refused; another with one to type, if it asks for one. */
static void pick_network(const char *ssid)
{
    if (muse_passcode_guest_blocks()) return;
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    bool failed = !strcmp(w.failed, ssid), known = is_saved(ssid);
    const muse_wifi_ap_t *ap = heard(ssid);
    strlcpy(s_join_ssid, ssid, sizeof(s_join_ssid));
#if CONFIG_MUSE_ENTERPRISE_WIFI
    if (failed && muse_wifi_untrusted(&s_cert) && !strcmp(s_cert.ssid, ssid)) {
        open_certificate();
        return;
    }
    if (ap && ap->enterprise && (!known || failed)) {
        open_text(s_join_ssid, "", false, MUSE_WIFI_USER_MAX, "Username", on_enterprise_username, PICKED_ON);
        return;
    }
#endif
    if (known ? !(failed && w.refused) : ap && !ap->secure) {
        muse_settings_set_wifi(s_join_ssid, "");
        show_networks();
        return;
    }
    open_text(s_join_ssid, "", true, MUSE_PASS_MAX, failed && w.refused ? "Wrong password" : ap || known ? "Password" : "Empty if it's open",
              on_wifi_pass, PICKED_ON);
}

static void on_net(lv_event_t *e)
{
    const char *ssid = net_name((int)(intptr_t)lv_event_get_user_data(e));
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    if (!strcmp(w.joining, ssid)) return;
    if (w.state == MUSE_WIFI_CONNECTED && !strcmp(w.ssid, ssid)) {
        open_network(ssid);
    } else {
        pick_network(ssid);
    }
}

static void on_net_hold(lv_event_t *e)
{
    const char *ssid = net_name((int)(intptr_t)lv_event_get_user_data(e));
    if (is_saved(ssid)) open_network(ssid);
}

static void add_net(int net)
{
    const char *ssid = net_name(net);
    const muse_wifi_ap_t *ap = heard(ssid);
    net_row_t *r = &s_nets[s_net_n++];
    void *user = (void *)(intptr_t)net;
    r->net = net;
    r->card = row(s_wifi_list, NULL, ssid, &r->text, NULL, NULL);
    r->signal = ap || net == NET_TOP ? wifi_signal_icon(r->card, ap ? ap->rssi : 0) : NULL;
    lv_obj_add_event_cb(r->card, on_net, LV_EVENT_SHORT_CLICKED, user);   /* not after a hold, as CLICKED would */
    lv_obj_add_event_cb(r->card, on_net_hold, LV_EVENT_LONG_PRESSED, user);
    if (r->signal) lv_obj_add_event_cb(r->signal, on_net_hold, LV_EVENT_LONG_PRESSED, user);
}

static void list_networks(bool on)
{
    lv_obj_clean(s_wifi_list);
    s_net_n = 0;
    if (!on) return;
    if (s_top[0]) add_net(NET_TOP);
    bool extra_known = s_extra[0] && is_saved(s_extra);
    for (int known = 1; known >= 0; known--) {
        int before = s_net_n;
        lv_obj_t *header = muse_charm_subheader(s_wifi_list);
        label(header, muse_charm_font(MUSE_CHARM_SUBTITLE), COLOR_TEXT, known ? "Known Networks" : "Other Networks");
        for (int i = 0; i < s_aps_n; i++) {
            if (is_saved(s_aps[i].ssid) == known && strcmp(s_aps[i].ssid, s_top)) add_net(i);
        }
        for (int i = 0; known && i < s_saved_n; i++) {   /* a scan never shows a hidden one */
            if (s_saved[i].hidden && !heard(s_saved[i].ssid) && strcmp(s_saved[i].ssid, s_top)) add_net(NET_SAVED + i);
        }
        if (s_extra[0] && extra_known == known) add_net(NET_EXTRA);
        if (s_net_n == before) lv_obj_delete(header);
    }
    if (s_searching || !s_net_n) note(s_wifi_list, s_searching ? "Searching..." : "No networks found");
}

static bool finger_down(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return true;
    }
    return false;
}

/* The network of that name that no row would show. */
static bool unlisted(const char *ssid)
{
    if (!ssid[0] || !strcmp(ssid, s_top) || heard(ssid)) return false;
    for (int i = 0; i < s_saved_n; i++) {
        if (s_saved[i].hidden && !strcmp(s_saved[i].ssid, ssid)) return false;
    }
    return true;
}

static void show_net(const net_row_t *r, const muse_wifi_status_t *w)
{
    const char *ssid = net_name(r->net);
    const muse_wifi_ap_t *ap = heard(ssid);
    bool joining = !strcmp(w->joining, ssid), here = !joining && w->state == MUSE_WIFI_CONNECTED && !strcmp(w->ssid, ssid);
    bool failed = !strcmp(w->failed, ssid) && (!here || w->refused);   /* in use: only that its new password was wrong */
    bool retrying = w->state == MUSE_WIFI_FAILED && !strcmp(w->ssid, ssid);
    const char *text = joining                       ? "Connecting..."
                       : failed                      ? w->why
                       : here                        ? "Connected"
                       : retrying                    ? w->detail
                       : !is_saved(ssid)             ? !ap ? "" : ap->secure ? "Secured" : "Open"
                       : r->net >= NET_SAVED && !ap ? "Hidden"
                                                     : "";
    set_text(r->text, text);
    muse_theme_set_style_text_color(r->text, lv_color_hex(!joining && (failed || retrying) ? COLOR_DANGER : COLOR_DIM), 0);
    lv_obj_set_state(r->card, LV_STATE_CHECKED, here);
    if (r->net == NET_TOP) {
        lv_obj_set_flag(r->signal, LV_OBJ_FLAG_HIDDEN, !here && !ap);
        if (here || ap) signal_set(r->signal, here ? w->rssi : ap->rssi);
    }
}

/* Rows name what they join by their place in s_aps and s_saved: both change only together with the rows, and never
 * under a finger. */
static void tick_networks(const muse_wifi_status_t *w)
{
    if (finger_down()) return;
    bool on = w->state != MUSE_WIFI_OFF;
    uint32_t gen = s_shown_scan_gen;
    int n = on ? muse_wifi_scan_results(s_aps, MAX_APS, &gen) : 0;
    bool scanned = gen != s_shown_scan_gen;
    if (!on) {
        s_searching = true;   /* again once it's on */
        s_search_start = lv_tick_get();
    } else if (s_searching && (scanned || lv_tick_elaps(s_search_start) > SEARCH_MS)) {
        s_searching = false;
        s_net_n = -1;
    } else if (s_searching && !muse_wifi_scanning()) {
        muse_wifi_scan();   /* refused while a join has the radio */
    }
    if (!on || s_searching) n = 0;
    muse_wifi_saved_t saved[MUSE_WIFI_SAVED_MAX];
    int saved_n = on ? muse_wifi_saved(saved, MUSE_WIFI_SAVED_MAX) : 0;
    bool relist = s_net_n < 0 || scanned || n != s_aps_n || !same_saved(saved, saved_n);
    s_shown_scan_gen = gen;
    s_aps_n = n;
    memcpy(s_saved, saved, saved_n * sizeof(saved[0]));
    s_saved_n = saved_n;

    /* A pick stays where it was tapped until it's the network in use. */
    char top[sizeof(s_top)] = "", extra[sizeof(s_extra)] = "";
    if (w->state == MUSE_WIFI_CONNECTED || (w->state == MUSE_WIFI_CONNECTING && s_net_n < 0 && !s_top[0])) {
        strlcpy(top, w->ssid, sizeof(top));
    } else if (w->state == MUSE_WIFI_CONNECTING) {
        strlcpy(top, s_top, sizeof(top));
    }
    if (strcmp(top, s_top)) {
        strlcpy(s_top, top, sizeof(s_top));
        relist = true;
    }
    if (on) strlcpy(extra, unlisted(w->joining) ? w->joining : unlisted(w->failed) ? w->failed : "", sizeof(extra));
    if (strcmp(extra, s_extra)) {
        strlcpy(s_extra, extra, sizeof(s_extra));
        relist = true;
    }
    if (relist) {
        list_networks(on);
        bool known_nearby = false;
        for (int i = 0; i < n; i++) known_nearby |= is_saved(s_aps[i].ssid);
        if (scanned && known_nearby && w->state == MUSE_WIFI_NOT_NEARBY) muse_wifi_apply();
    }
    for (int i = 0; i < s_net_n; i++) show_net(&s_nets[i], w);
}
#else   /* !CONFIG_MUSE_CHARM_UI */

/* Returns true when fresh results include a saved network. */
static bool rebuild_scan_list(void)
{
    uint32_t gen;
    int n = muse_wifi_scan_results(s_aps, MAX_APS, &gen);
    if (gen == s_shown_scan_gen) {
        return false;
    }
    bool fresh = s_shown_scan_gen != UINT32_MAX, saved_seen = false;
    s_shown_scan_gen = gen;
    s_saved_n = muse_wifi_saved(s_saved, MUSE_WIFI_SAVED_MAX);
    lv_obj_clean(s_wifi_list);
    for (int i = 0; i < n; i++) {
        lv_obj_t *v;
        row(s_wifi_list, NULL, s_aps[i].ssid, &v, on_wifi_ap, (void *)(intptr_t)i);
        bool saved = is_saved(s_aps[i].ssid);
        saved_seen |= saved;
        const char *kind = saved ? "saved" : s_aps[i].secure ? "secured" : "open";
        char buf[24];
        if (muse_board->epaper) {
            snprintf(buf, sizeof(buf), "%s", T(kind));
        } else {
            snprintf(buf, sizeof(buf), "%s  %d dBm", T(kind), s_aps[i].rssi);
        }
        set_text(v, buf);
    }
    if (gen && !n) {
        note(s_wifi_list, "No networks found");
    }
    return fresh && saved_seen;
}
#endif

static bool sta_mac(uint8_t m[6])
{
#if CONFIG_ESP_HOSTED_ENABLED
    /* The Wi-Fi coprocessor's, asked once: the call queues behind its other RPCs. */
    static uint8_t s_mac[6];
    static bool s_have;
    if (!s_have) {
        s_have = esp_wifi_get_mac(WIFI_IF_STA, s_mac) == ESP_OK;
    }
    memcpy(m, s_mac, sizeof(s_mac));
    return s_have;
#else
    return esp_read_mac(m, ESP_MAC_WIFI_STA) == ESP_OK;
#endif
}

#if CONFIG_MUSE_CHARM_UI
static void on_connect(lv_event_t *e)
{
    (void)e;
    pick_network(s_network_ssid);
}
#endif

#if CONFIG_MUSE_CHARM_UI
/* On the network's page. A change is saved a moment after Save, which may be after the way back here. */
static void show_proxy_type(void)
{
    network_proxy_config_t config;
    s_proxy_saving = muse_link_wifi_proxy_get(s_network_ssid, &config) == 1;
    set_text(s_proxy_type, config.type == NETWORK_PROXY_OFF ? "Off" : config.type == NETWORK_PROXY_HTTP ? "HTTP" : "SOCKS5");
    network_proxy_wipe(&config, sizeof(config));
}
#endif

static void build_network(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_network = page(tile, "Network", true, &list);
    subtitle(list, s_network_ssid);
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    if (w.state == MUSE_WIFI_CONNECTED && !strcmp(w.ssid, s_network_ssid)) {
        set_text(info_row(list, "IP Address"), w.ip);
        set_val(info_row(list, "Signal"), "%d dBm", w.rssi);
    }
#if CONFIG_MUSE_CHARM_UI
    else if (w.state != MUSE_WIFI_OFF) {
        muse_charm_main_button(button(list, LV_SYMBOL_WIFI " Connect", COLOR_ACCENT, on_connect, NULL), true);
    }
#endif
#if CONFIG_MUSE_ENTERPRISE_WIFI
    if (muse_wifi_untrusted(&s_cert) && !strcmp(s_cert.ssid, s_network_ssid)) {
        row(list, NULL, "Check Certificate", NULL, on_certificate, NULL);
    }
#endif
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *password;
    group(row(list, NULL, "Password", &password, on_password, NULL));
    const muse_wifi_saved_t *known = saved_net(s_network_ssid);
    set_text(password, known && known->open ? "None" : "********");
    s_proxy_row = row(list, NULL, "Proxy", &s_proxy_type, on_wifi_proxy, NULL);
    show_proxy_type();
    s_forget_row = button(list, LV_SYMBOL_TRASH " Forget Network", COLOR_DANGER, on_forget, NULL);
    group(s_forget_row);
#else
    row(list, NULL, "Change Password", NULL, on_password, NULL);
    s_proxy_row = row(list, NULL, "Proxy", NULL, on_wifi_proxy, NULL);
    s_forget_row = button(list, "Forget Network", COLOR_DANGER, on_forget, NULL);
#endif
}

static void build_saved(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_saved_page = page(tile, CHARM_OR("Known Networks", "Saved Networks"), true, &list);
    s_wifi_saved = column(list);
    s_saved_n = -1;
}

#if !CONFIG_MUSE_CHARM_UI
static void build_add(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_add = page(tile, "Add Network", true, &list);
    s_wifi_list = column(list);
    s_shown_scan_gen = UINT32_MAX;
    s_wifi_scan_btn = button(list, "Scan Again", COLOR_ACCENT, on_wifi_scan, &s_wifi_scan_lbl);
    row(list, LV_SYMBOL_EDIT, "Other Network...", NULL, on_wifi_other, NULL);
    muse_wifi_scan();
}
#endif

static void build_advanced(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_advanced = page(tile, "Advanced", true, &list);
#if CONFIG_MUSE_CHARM_UI
    s_saved_row = row(list, LV_SYMBOL_WIFI, "Known Networks", NULL, on_nav, (void *)&SAVED_NETWORKS);
#endif
    lv_obj_t *mac = info_row(list, "MAC Address");
    uint8_t m[6];
    if (sta_mac(m)) {
        char buf[18];
        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
        lv_label_set_text(mac, buf);
    }
}

static const page_t WIFI_ADVANCED = { &s_advanced, build_advanced, &WIFI };
#if CONFIG_MUSE_CHARM_UI
static const page_t SAVED_NETWORKS = { &s_saved_page, build_saved, &WIFI_ADVANCED };
#else
static const page_t ADD_NETWORK = { &s_add, build_add, &WIFI };
static const page_t SAVED_NETWORKS = { &s_saved_page, build_saved, &WIFI };
#endif

static void build_wifi_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_wifi = page(tile, "Wi-Fi", true, &list);
    s_wifi_sw = switch_row(list, "Wi-Fi", muse_settings_wifi_on(), on_wifi_sw);
#if CONFIG_MUSE_CHARM_UI
    s_wifi_list = column(list);
    s_signal_dbm = false;
    s_top[0] = s_extra[0] = '\0';
    s_net_n = -1;
    s_searching = true;
    s_search_start = lv_tick_get();
    muse_wifi_scan_results(s_aps, MAX_APS, &s_shown_scan_gen);
    muse_wifi_scan();
    lv_obj_t *actions = column(list);
    group(actions);
    s_wifi_scan_btn = button(actions, LV_SYMBOL_REFRESH " Scan Again", COLOR_ACCENT, on_wifi_scan, &s_wifi_scan_lbl);
    s_wifi_add = button(actions, LV_SYMBOL_PLUS " Add Network", COLOR_ACCENT, on_wifi_other, NULL);
    row(actions, LV_SYMBOL_SETTINGS, "Advanced", NULL, on_nav, (void *)&WIFI_ADVANCED);
#else
    row(list, LV_SYMBOL_WIFI, "Connection", &s_wifi_status, on_connected, NULL);
    s_wifi_add = row(list, LV_SYMBOL_PLUS, "Add Network", NULL, on_nav, (void *)&ADD_NETWORK);
    s_saved_row = row(list, NULL, "Saved Networks", NULL, on_nav, (void *)&SAVED_NETWORKS);
    row(list, NULL, "Advanced", NULL, on_nav, (void *)&WIFI_ADVANCED);
#endif
}

static void tick_wifi(void)
{
#if CONFIG_MUSE_ENTERPRISE_WIFI
    if (s_signing_in && open_certificate()) {
        s_signing_in = false;
        return;
    }
#endif
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    if (s_current == s_saved_page) {
        rebuild_saved_list();
        tick_saved_list(&w);
        return;
    }
    bool on = w.state != MUSE_WIFI_OFF;
#if CONFIG_MUSE_CHARM_UI
    tick_networks(&w);
    set_text(s_wifi_scan_lbl, muse_wifi_scanning() ? "Scanning..." : "Scan Again");
    lv_obj_set_flag(s_wifi_scan_btn, LV_OBJ_FLAG_HIDDEN, !on);
#else
    if (s_current == s_add) {
        lv_obj_set_flag(s_wifi_scan_btn, LV_OBJ_FLAG_HIDDEN, !on);
        lv_obj_set_flag(s_wifi_list, LV_OBJ_FLAG_HIDDEN, !on);
        set_text(s_wifi_scan_lbl, muse_wifi_scanning() ? "Scanning..." : "Scan Again");
        if (rebuild_scan_list() && w.state == MUSE_WIFI_NOT_NEARBY) muse_wifi_apply();
        return;
    }
    const char *status;
    switch (w.state) {
    case MUSE_WIFI_OFF: status = "Off"; break;
    case MUSE_WIFI_CONNECTED: status = w.ssid; break;
    case MUSE_WIFI_CONNECTING: status = "Connecting..."; break;
    case MUSE_WIFI_NO_NETWORK: status = "No saved networks"; break;
    case MUSE_WIFI_NOT_NEARBY: status = "Out of range"; break;
    default: status = w.detail[0] ? w.detail : "Connection failed"; break;
    }
    set_text(s_wifi_status, status);
#endif
    lv_obj_set_state(s_wifi_sw, LV_STATE_CHECKED, on);
    lv_obj_set_flag(s_wifi_add, LV_OBJ_FLAG_HIDDEN, !on);
}

/* ---------- Muse ---------- */

static void on_muse_host_done(const char *text)
{
    s_host_bad_us = muse_settings_set_server_host(text) ? 0 : esp_timer_get_time();
}
static void on_muse_vm_done(const char *text) { muse_settings_set_vm_id(text); }

static void on_muse_token_done(const char *text)
{
    if (text[0]) {
        s_token_bad_us = muse_settings_set_device_token(text, false) == ESP_OK ? 0 : esp_timer_get_time();
    }
}

/* A valid token is stored and the device restarts to use it. */
static void on_muse_sdk_token_done(const char *text)
{
    if (text[0] && !muse_link_sdk_token_set(text)) {
        s_sdk_token_bad_us = esp_timer_get_time();
    }
}

static void on_muse_sdk_token(lv_event_t *e)
{
    (void)e;
    open_text("SDK Token", "", true, 48 /* mgst_ and 43 more */, CHARM_OR("Empty keeps it", "Empty keeps the current one; a new one restarts"),
              on_muse_sdk_token_done, s_account);
}

static void on_muse_host(lv_event_t *e)
{
    (void)e;
    char host[MUSE_HOST_MAX + 1];
    muse_settings_server_host(host);
    open_text("Muse Server", host, false, MUSE_HOST_MAX, "Empty for the default", on_muse_host_done, s_account);
}

static void on_muse_vm(lv_event_t *e)
{
    (void)e;
    char vm[MUSE_VM_MAX + 1];
    muse_settings_vm_id(vm);
    open_text("VM ID", vm, false, MUSE_VM_MAX, "Optional", on_muse_vm_done, s_account);
}

static void on_muse_token(lv_event_t *e)
{
    (void)e;
    open_text("Device Token", "", true, MUSE_TOKEN_MAX, CHARM_OR("Empty keeps it", "Empty keeps the current one"), on_muse_token_done, s_account);
}

static void on_muse_test(lv_event_t *e)
{
    (void)e;
    muse_chat_test();
}

#if CONFIG_MUSE_CHARM_UI
static void reset_pairing(void)
{
    go_back();
    muse_link_reset_setup();
}

static void on_link_reset(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    confirm_erase("Reset Pairing?", "Erases pairing, networks, passcode, settings, apps and files.", reset_pairing);
}
#else
static void reset_pairing(lv_event_t *e)
{
    (void)e;
    go_back();
    muse_link_reset_setup();
}

static void on_link_reset(lv_event_t *e)
{
    (void)e;
    confirm_action("Reset Pairing?", "Clears pairing, Wi-Fi, passcode, settings, apps, files and clips.", "Reset", reset_pairing);
}
#endif

static void build_account(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_account = page(tile, "Advanced", true, &list);
    row(list, NULL, "Server", &s_muse_host, on_muse_host, NULL);
    row(list, NULL, "VM ID", &s_muse_vm, on_muse_vm, NULL);
    row(list, NULL, "Device Token", &s_muse_token, on_muse_token, NULL);
    row(list, NULL, "SDK Token", &s_muse_sdk_token, on_muse_sdk_token, NULL);
    note(list, "A device token overrides your paired account. Get an SDK token at gadgets.muse.ai.");
}

static const page_t ACCOUNT = { &s_account, build_account, &MUSE };

static void build_muse_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_muse = page(tile, "Muse", true, &list);
#if CONFIG_MUSE_CHARM_UI
    s_link_status = info_row(list, "Muse App");
    s_muse_status = info_row(list, "Server");
#else
    s_link_status = note(list, "");
    s_muse_status = note(list, "");
#endif
    group(button(list, CHARM_OR(LV_SYMBOL_REFRESH " Test Connection", "Test Connection"), COLOR_ACCENT, on_muse_test, NULL));
    row(list, CHARM_OR(LV_SYMBOL_SETTINGS, NULL), "Advanced", NULL, on_nav, (void *)&ACCOUNT);
}

static void tick_muse(void)
{
    char link[96];
#if CONFIG_MUSE_CHARM_UI
    /* Paired: the link's state; else what to do. */
    strlcpy(link, T(!muse_link_vm_linked()            ? "Not paired"
                    : muse_link_sdk_token_changed() ? "SDK token changed. Pair again."
                                                    : muse_link_state_name(muse_link_state())), sizeof(link));
#else
    const char *paired = !muse_link_vm_linked()    ? "not paired"
                         : muse_link_sdk_token_changed() ? "paired with another SDK token, pair again to use this one"
                                                         : "paired";
    snprintf(link, sizeof(link), T("Muse app: %s\n%s"), T(paired), T(muse_link_state_name(muse_link_state())));
#endif
    set_text(s_link_status, link);
    muse_chat_status_t h;
    muse_chat_status(&h);
    char buf[96];
    if (h.detail[0]) {
        snprintf(buf, sizeof(buf), "%s\n%s", T(muse_chat_state_name(h.state)), h.detail);
    } else {
        strlcpy(buf, muse_chat_state_name(h.state), sizeof(buf));
    }
    set_text(s_muse_status, buf);
    muse_theme_set_style_text_color(s_muse_status, lv_color_hex(h.state == MUSE_CHAT_REACHABLE ? COLOR_OK :
                                                             h.state == MUSE_CHAT_UNREACHABLE ? COLOR_WARN : COLOR_DIM), 0);

    if (s_current != s_account) return;
    char host[MUSE_HOST_MAX + 1], vm[MUSE_VM_MAX + 1];
    muse_settings_server_host(host);
    muse_settings_vm_id(vm);
    if (s_host_bad_us && esp_timer_get_time() - s_host_bad_us < 5000000) {
        set_text(s_muse_host, "Not allowed");
    } else {
        s_host_bad_us = 0;
        set_text(s_muse_host, host);
    }
    /* One set here, else the one it connected to. */
    set_text(s_muse_vm, vm[0] ? vm : h.vm_id[0] ? h.vm_id : "Not set");
    /* The device token is a credential, so none of it shows. Pairing stores one
     * (muse_link_vm_linked); one typed in here overrides it. */
    if (s_token_bad_us && esp_timer_get_time() - s_token_bad_us < 5000000) {
        set_text(s_muse_token, "Not saved");   /* the store refused it */
    } else {
        s_token_bad_us = 0;
        set_text(s_muse_token, muse_settings_device_token_len() ? "Set here" :
                                muse_link_vm_linked() ? "Set" : "Not set");
    }
    /* None of the SDK token shows (a screenshot ends up in a transcript):
     * whether one is set, its length and the start of its SHA-256 on a second
     * line, as the firmware logs it (main/token_fp.h). Two lines: the value
     * column is 130 px. */
    unsigned sdk_len;
    char sdk_fp[MUSE_LINK_FP_HEX];
    bool sdk = muse_link_sdk_token_fp(&sdk_len, sdk_fp);
    if (sdk) {
        snprintf(buf, sizeof(buf), sdk_fp[0] ? "Set, %u chars\n%s" : "Set, %u chars", sdk_len, sdk_fp);
    }
    if (s_sdk_token_bad_us && esp_timer_get_time() - s_sdk_token_bad_us < 5000000) {
        set_text(s_muse_sdk_token, "Not a token");
    } else {
        s_sdk_token_bad_us = 0;
        set_text(s_muse_sdk_token, sdk ? buf : "Not set");
    }
}

/* ---------- Bluetooth ---------- */

static void on_ble_sw(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    CHARM_OR(muse_settings_set_bluetooth_on(on), muse_ble_phone_setup(on));
}

#if CONFIG_MUSE_CHARM_UI
static void on_pair_phone(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    bool pair = !muse_ble_setup_window_open();
    if (pair && !muse_settings_bluetooth_on()) muse_settings_set_bluetooth_on(true);
    muse_ble_phone_setup(pair);
}

static void show_device_name(void)
{
    char name[MUSE_DEVICE_NAME_MAX + 1];
    muse_settings_device_name(name);
    set_text(s_ble_name, name[0] ? name : "Amulet");
}

static void on_device_name_done(const char *name)
{
    muse_settings_set_device_name(name);
    show_device_name();
}

static void on_device_name(lv_event_t *e)
{
    (void)e;
    char name[MUSE_DEVICE_NAME_MAX + 1];
    muse_settings_device_name(name);
    open_text("Name", name, false, MUSE_DEVICE_NAME_MAX, "Amulet", on_device_name_done, s_ble);
}
#endif

static void on_ble_forget(lv_event_t *e)
{
    (void)e;
    go_back();
    muse_ble_forget_all();
}

static void ask_forget_phones(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    confirm_action("Forget Phones?", "You will need to pair again.", "Forget", on_ble_forget);
}

#if CONFIG_MUSE_CHARM_UI
static void on_ble_asleep_sw(lv_event_t *e)
{
    muse_settings_set_ble_asleep(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

static void build_ble_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_ble = page(tile, "Bluetooth", true, &list);
#if CONFIG_MUSE_CHARM_UI
    s_ble_sw = switch_row(list, "Bluetooth", muse_settings_bluetooth_on(), on_ble_sw);
    s_ble_used = column(list);
    s_ble_status = info_row(s_ble_used, "Phone");
    switch_row(s_ble_used, "Stay On While Asleep", muse_settings_ble_asleep(), on_ble_asleep_sw);
    note(s_ble_used, "The Muse app can reach the charm while its screen is off. Uses more battery. Battery Saver turns it off anyway.");
    group(row(list, NULL, "Name", &s_ble_name, on_device_name, NULL));   /* a phone shows it once it connects again */
    show_device_name();
#else
    s_ble_sw = switch_row(list, "Phone Setup", muse_settings_ble_on(), on_ble_sw);
    s_ble_status = note(list, "");
#endif
    section(list, "Pairing");
#if CONFIG_MUSE_CHARM_UI
    button(list, "Pair Phone", COLOR_TEXT, on_pair_phone, &s_ble_pair);
#endif
    button(list, "Reset Pairing", COLOR_DANGER, on_link_reset, &s_link_reset_lbl);
    button(list, "Forget Paired Phones", COLOR_DANGER, ask_forget_phones, NULL);
    note(list, CHARM_OR("Open the Muse app to pair. Pair Phone also lets a paired phone change Wi-Fi and account settings. It ends after 10 minutes.",
                        "Open the Muse app to pair. After pairing, turn on Phone Setup to change Wi-Fi or account settings within 10 minutes."));
}

static void tick_ble(void)
{
    muse_ble_status_t b;
    muse_ble_status(&b);
    char buf[96];
    switch (b.state) {
    case MUSE_BLE_OFF:
        #if CONFIG_MUSE_CHARM_UI
        strlcpy(buf, T("Not connected"), sizeof(buf));
#else
        strlcpy(buf, T("Off"), sizeof(buf));
#endif
        break;
    case MUSE_BLE_ADVERTISING:
        snprintf(buf, sizeof(buf), T("Visible as %s"), b.name);
        break;
    case MUSE_BLE_CONNECTED:
    default:
#if CONFIG_MUSE_CHARM_UI
        strlcpy(buf, T(b.secure ? "Connected, paired" : "Connected, not paired"), sizeof(buf));
#else
        snprintf(buf, sizeof(buf), T("Phone connected\n%s"), T(b.secure ? "Paired" : "Waiting for pairing"));
#endif
        break;
    }
    set_text(s_ble_status, buf);
    muse_theme_set_style_text_color(s_ble_status, lv_color_hex(b.state == MUSE_BLE_CONNECTED && b.secure ? COLOR_OK : COLOR_DIM), 0);
    bool on = CHARM_OR(muse_settings_bluetooth_on(), muse_settings_ble_on());
#if CONFIG_MUSE_CHARM_UI
    lv_obj_set_hidden(s_ble_used, !on);
    set_text(s_ble_pair, muse_ble_setup_window_open() ? "Stop Pairing" : "Pair Phone");
#endif
    if (on != lv_obj_has_state(s_ble_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_ble_sw, LV_STATE_CHECKED, on);
    }
}

#if CONFIG_MUSE_CHARM_UI
/* ---------- Date & time ---------- */

static const page_t SYSTEM, DATE_TIME, SYNC_FROM, ZONES, REGION, PICK_DATE, PICK_TIME;
static const char *const SYNC_NAMES[MUSE_CLOCK_SYNC_COUNT] = { "NTP and Phone", "NTP", "Phone" };
static lv_obj_t *s_auto_time_sw, *s_auto_time_val, *s_sync_row, *s_sync_val, *s_sync_checks[MUSE_CLOCK_SYNC_COUNT];
static lv_obj_t *s_date_row, *s_date_val, *s_time_row, *s_time_val, *s_zone_val;
static lv_obj_t *s_hours_sw, *s_auto_zone_sw, *s_auto_zone_val, *s_utc_check;
/* Room for muse_tz.c's regions and the zones of its largest one; past either, the rest are left off the page. */
#define MAX_REGIONS 8
#define MAX_CITIES 32
static lv_obj_t *s_region_vals[MAX_REGIONS], *s_city_checks[MAX_CITIES];
static int s_region_first[MAX_REGIONS], s_regions;   /* each region's first zone in MUSE_TZ */
static int s_region_shown;                 /* the one on the cities' page */
static lv_obj_t *s_pickers[3], *s_picker_title;

/* Gives a row that has one label a second line under it, and returns that. */
static lv_obj_t *second_line(lv_obj_t *card)
{
    lv_obj_t *t = lv_obj_get_child(card, 0);
    lv_obj_t *col = lv_obj_create(card);
    lv_obj_remove_style_all(col);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(col, (void *)ROW_COLUMN);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 2, 0);
    lv_obj_move_to_index(col, 0);
    lv_obj_set_parent(t, col);
    lv_obj_set_flex_grow(t, 0);
    wraps(t, lv_pct(100));
    lv_obj_t *v = label(col, stacked_font(true), COLOR_DIM, "");
    wraps(v, lv_pct(100));
    lv_obj_set_user_data(v, (void *)ROW_VALUE);
    lv_obj_add_flag(v, LV_OBJ_FLAG_HIDDEN);
    return v;
}

static void format_date(const struct tm *tm, char *out, size_t n)
{
    static const char *const DAYS[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    snprintf(out, n, "%s, %s %d, %d", DAYS[tm->tm_wday], MONTHS[tm->tm_mon], tm->tm_mday, tm->tm_year + 1900);
}

/* "GMT-5", "GMT+5:30" */
static void format_offset(int min, char *out, size_t n)
{
    int len = snprintf(out, n, "GMT%c%d", min < 0 ? '-' : '+', abs(min) / 60);
    if (min % 60) {
        snprintf(out + len, n - len, ":%02d", abs(min) % 60);
    }
}

static int64_t utc_now(void)
{
    int64_t ms;
    int16_t off;
    uint8_t flags;
    muse_clock_get(&ms, &off, &flags);
    return ms == INT64_MIN ? 0 : ms / 1000;
}

static void on_auto_time_sw(lv_event_t *e)
{
    muse_clock_set_automatic(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    muse_settings_ui_tick(true);
}

static void on_hours_sw(lv_event_t *e)
{
    muse_clock_set_24h(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void build_date_time(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_date_time = page(tile, "Date & Time", true, &list);
    s_auto_time_sw = switch_row(list, "Automatic", muse_clock_automatic(), on_auto_time_sw);
    s_auto_time_val = second_line(lv_obj_get_parent(s_auto_time_sw));
    s_sync_row = row(list, NULL, "Sync From", &s_sync_val, on_nav, (void *)&SYNC_FROM);
    s_date_row = row(list, NULL, "Date", &s_date_val, on_nav, (void *)&PICK_DATE);
    s_time_row = row(list, NULL, "Time", &s_time_val, on_nav, (void *)&PICK_TIME);
    group(row(list, NULL, "Time Zone", &s_zone_val, on_nav, (void *)&ZONES));
    s_hours_sw = switch_row(list, "24-Hour Time", muse_clock_24h(), on_hours_sw);
}

static void tick_date_time(void)
{
    char buf[40], at[16];
    struct tm tm;
    bool automatic = muse_clock_automatic();
    int64_t synced = muse_clock_synced_at();
    if (!automatic) {
        strlcpy(buf, T("Set by hand"), sizeof(buf));
    } else if (synced && muse_clock_local_at(synced, &tm)) {
        muse_clock_text(tm.tm_hour * 60 + tm.tm_min, at, sizeof(at));
        snprintf(buf, sizeof(buf), T("Synced %s"), at);
    } else {
        strlcpy(buf, T("Not synced yet"), sizeof(buf));
    }
    set_text(s_auto_time_val, buf);
    lv_obj_set_flag(s_sync_row, LV_OBJ_FLAG_HIDDEN, !automatic);
    set_text(s_sync_val, SYNC_NAMES[muse_clock_sync_from()]);
    if (muse_clock_local(&tm)) {
        format_date(&tm, buf, sizeof(buf));
        set_text(s_date_val, buf);
        muse_clock_text(tm.tm_hour * 60 + tm.tm_min, buf, sizeof(buf));
        set_text(s_time_val, buf);
    } else {
        set_text(s_date_val, "Not set");
        set_text(s_time_val, "Not set");
    }
    muse_charm_button_enable(s_date_row, !automatic);
    muse_charm_button_enable(s_time_row, !automatic);
    int zone = muse_clock_zone();
    if (muse_clock_zone_from_phone()) {
        set_text(s_zone_val, "From your phone");
    } else if (zone >= 0) {
        muse_tz_city(zone, buf, sizeof(buf));
        set_text(s_zone_val, buf);
    } else {
        set_text(s_zone_val, "Not set");
    }
    if (muse_clock_24h() != lv_obj_has_state(s_hours_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_hours_sw, LV_STATE_CHECKED, muse_clock_24h());   /* as the phone says */
    }
}

static const page_t DATE_TIME = { &s_date_time, build_date_time, &SYSTEM };

static void on_sync_from(lv_event_t *e)
{
    muse_clock_set_sync_from((muse_clock_sync_t)(intptr_t)lv_event_get_user_data(e));
    muse_settings_ui_tick(true);
}

static void build_sync_from(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_sync_from = page(tile, "Sync From", true, &list);
    for (int i = 0; i < MUSE_CLOCK_SYNC_COUNT; i++) {
        choice_row(list, SYNC_NAMES[i], &s_sync_checks[i], on_sync_from, (void *)(intptr_t)i);
    }
}

static void tick_sync_from(void)
{
    for (int i = 0; i < MUSE_CLOCK_SYNC_COUNT; i++) {
        set_check(s_sync_checks[i], i == (int)muse_clock_sync_from());
    }
}

static const page_t SYNC_FROM = { &s_sync_from, build_sync_from, &DATE_TIME };

/* Time zone: from the phone, or a city by its region (the part of its name before the '/'). */
static bool same_region(int a, int b)
{
    size_t n = strcspn(MUSE_TZ[a].name, "/");
    return !strncmp(MUSE_TZ[a].name, MUSE_TZ[b].name, n + 1);
}

static const char *region_name(int zone)
{
    static char name[16];
    strlcpy(name, MUSE_TZ[zone].name, sizeof(name));
    name[strcspn(name, "/")] = '\0';
    return strcmp(name, "America") ? name : "Americas";
}

static void on_auto_zone_sw(lv_event_t *e)
{
    muse_clock_set_auto_zone(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void on_region(lv_event_t *e)
{
    s_region_shown = s_region_first[(intptr_t)lv_event_get_user_data(e)];
    open_page(&REGION);
}

static void on_city(lv_event_t *e)
{
    muse_clock_set_zone((int)(intptr_t)lv_event_get_user_data(e));
    muse_settings_ui_tick(true);
}

static void build_zones(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_zones = page(tile, "Time Zone", true, &list);
    s_auto_zone_sw = switch_row(list, "Automatic", muse_clock_auto_zone(), on_auto_zone_sw);
    s_auto_zone_val = second_line(lv_obj_get_parent(s_auto_zone_sw));
    int utc = muse_tz_find("Etc/UTC");
    s_regions = 0;
    for (int z = 0; z < MUSE_TZ_COUNT && s_regions < MAX_REGIONS; z++) {
        if (z != utc && (z == 0 || !same_region(z, z - 1))) {
            s_region_first[s_regions] = z;
            lv_obj_t *region = row(list, NULL, region_name(z), &s_region_vals[s_regions], on_region, (void *)(intptr_t)s_regions);
            if (!s_regions) group(region);
            s_regions++;
        }
    }
    choice_row(list, "UTC", &s_utc_check, on_city, (void *)(intptr_t)utc);
}

static void tick_zones(void)
{
    char buf[40];
    bool on = muse_clock_auto_zone();
    if (on != lv_obj_has_state(s_auto_zone_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_auto_zone_sw, LV_STATE_CHECKED, on);
    }
    if (!on) {
        buf[0] = '\0';
    } else if (muse_clock_zone_from_phone()) {
        strlcpy(buf, T("From your phone"), sizeof(buf));
    } else {
        strlcpy(buf, T("Not synced yet"), sizeof(buf));
    }
    set_text(s_auto_zone_val, buf);
    int zone = muse_clock_zone();
    for (int i = 0; i < s_regions; i++) {
        buf[0] = '\0';
        if (zone >= 0 && same_region(zone, s_region_first[i])) {
            muse_tz_city(zone, buf, sizeof(buf));
        }
        set_text(s_region_vals[i], buf);
    }
    set_check(s_utc_check, zone == muse_tz_find("Etc/UTC"));
}

static const page_t ZONES = { &s_zones, build_zones, &DATE_TIME };

/* A zone on the shown region's page: in that region, and within the checks' room. */
static bool on_region_page(int z)
{
    return z < MUSE_TZ_COUNT && z - s_region_shown < MAX_CITIES && same_region(z, s_region_shown);
}

static void build_region(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_region = page(tile, region_name(s_region_shown), true, &list);
    int64_t now = utc_now();
    for (int z = s_region_shown; on_region_page(z); z++) {
        char text[40];
        muse_tz_city(z, text, sizeof(text));
        lv_obj_t *c = choice_row(list, text, &s_city_checks[z - s_region_shown], on_city, (void *)(intptr_t)z);
        format_offset(muse_tz_offset(z, now), text, sizeof(text));
        set_text(second_line(c), text);
    }
}

static void tick_region(void)
{
    for (int z = s_region_shown; on_region_page(z); z++) {
        set_check(s_city_checks[z - s_region_shown], z == muse_clock_zone());
    }
}

static const page_t REGION = { &s_region, build_region, &ZONES };

/* The date and time pickers, laid out as Wear's: the active column's name, the columns, the confirm button. A swipe
 * right leaves without a change. */
#define PICKER_TITLE_Y 14
#define PICKER_TITLE_H 24
#define PICKERS_Y 44
#define PICKERS_H 124
#define PICKER_CONFIRM_BOTTOM 8

static const char *const *s_picker_names;   /* s_pickers' */

static void on_picker_active(lv_event_t *e)
{
    lv_obj_t *picker = lv_event_get_param(e);
    for (int i = 0; i < 3; i++) {
        if (s_pickers[i] == picker) {
            set_text(s_picker_title, s_picker_names[i]);
        }
    }
}

static lv_obj_t *picker_page(lv_obj_t *tile, const char *const *names, lv_event_cb_t confirm)
{
    s_picker_names = names;
    memset(s_pickers, 0, sizeof(s_pickers));
    s_picker = lv_obj_create(tile);
    lv_obj_remove_style_all(s_picker);
    lv_obj_set_size(s_picker, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_picker, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_picker, LV_OBJ_FLAG_HIDDEN);
    catch_swipes(s_picker);
    s_picker_title = label(s_picker, s_font_title, MUSE_CHARM_PRIMARY, "");
    int line = lv_font_get_line_height(muse_charm_font(MUSE_CHARM_TITLE));
    lv_obj_align(s_picker_title, LV_ALIGN_TOP_MID, 0, muse_charm_px(PICKER_TITLE_Y) + (muse_charm_px(PICKER_TITLE_H) - line) / 2);
    lv_obj_t *row = muse_charm_pickers(s_picker, PICKERS_H);
    lv_obj_add_event_cb(row, on_picker_active, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, muse_charm_px(PICKERS_Y));
    lv_obj_t *ok = muse_charm_confirm_button(s_picker);
    lv_obj_align(ok, LV_ALIGN_BOTTOM_MID, 0, -muse_charm_px(PICKER_CONFIRM_BOTTOM));
    lv_obj_add_event_cb(ok, confirm, LV_EVENT_CLICKED, NULL);
    return row;
}

/* first to last, one to a line */
static const char *numbers(int first, int last, const char *fmt)
{
    static char text[5 * 100 + 1];
    size_t n = 0;
    for (int i = first; i <= last; i++) {
        n += snprintf(text + n, sizeof(text) - n, fmt, i);
        text[n++] = i < last ? '\n' : '\0';
    }
    return text;
}

/* What a picker starts from: now, or noon on a plain day while the clock isn't set. */
static struct tm picker_start(void)
{
    struct tm tm = { .tm_year = 126, .tm_mday = 1, .tm_hour = 12 };
    muse_clock_local(&tm);
    return tm;
}

static void on_time_picked(lv_event_t *e)
{
    (void)e;
    struct tm tm = picker_start();
    tm.tm_hour = (int)lv_roller_get_selected(s_pickers[0]);
    tm.tm_min = (int)lv_roller_get_selected(s_pickers[1]);
    tm.tm_sec = 0;
    if (s_pickers[2]) {
        tm.tm_hour = (tm.tm_hour + 1) % 12 + (lv_roller_get_selected(s_pickers[2]) ? 12 : 0);
    }
    muse_clock_set_local(&tm);
    go_back();
}

static void build_time_picker(lv_obj_t *tile)
{
    static const char *const NAMES[] = { "Hour", "Minute", "AM/PM" };
    struct tm tm = picker_start();
    bool h24 = muse_clock_24h();
    lv_obj_t *row = picker_page(tile, NAMES, on_time_picked);
    s_pickers[0] = muse_charm_picker(row, h24 ? numbers(0, 23, "%02d") : numbers(1, 12, "%d"), true);
    lv_roller_set_selected(s_pickers[0], h24 ? tm.tm_hour : (tm.tm_hour + 11) % 12, LV_ANIM_OFF);
    muse_charm_picker_separator(row, ":");
    s_pickers[1] = muse_charm_picker(row, numbers(0, 59, "%02d"), true);
    lv_roller_set_selected(s_pickers[1], tm.tm_min, LV_ANIM_OFF);
    if (!h24) {
        s_pickers[2] = muse_charm_picker(row, "AM\nPM", false);
        lv_roller_set_selected(s_pickers[2], tm.tm_hour >= 12, LV_ANIM_OFF);
        lv_obj_set_style_margin_left(s_pickers[2], muse_charm_px(6), 0);
    }
    muse_charm_picker_activate(s_pickers[0]);
}

#define PICKER_FIRST_YEAR 2024   /* the clock's floor */
#define PICKER_LAST_YEAR 2099    /* the clock chip's two digits */

/* The day column for the month and year chosen; the day stays, or becomes the month's last. */
static void fit_days(lv_event_t *e)
{
    (void)e;
    static int shown;
    int month = (int)lv_roller_get_selected(s_pickers[0]) + 1;
    int year = (int)lv_roller_get_selected(s_pickers[2]) + PICKER_FIRST_YEAR;
    int64_t next = month == 12 ? muse_tz_seconds(year + 1, 1, 1) : muse_tz_seconds(year, month + 1, 1);
    int days = (int)((next - muse_tz_seconds(year, month, 1)) / (24 * 3600));
    if (e && days == shown) {
        return;
    }
    uint32_t day = lv_roller_get_selected(s_pickers[1]);
    lv_roller_set_options(s_pickers[1], numbers(1, days, "%d"), LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(s_pickers[1], LV_MIN(day, (uint32_t)days - 1), LV_ANIM_OFF);
    shown = days;
}

static void on_date_picked(lv_event_t *e)
{
    (void)e;
    struct tm tm = picker_start();
    tm.tm_mon = (int)lv_roller_get_selected(s_pickers[0]);
    tm.tm_mday = (int)lv_roller_get_selected(s_pickers[1]) + 1;
    tm.tm_year = (int)lv_roller_get_selected(s_pickers[2]) + PICKER_FIRST_YEAR - 1900;
    muse_clock_set_local(&tm);
    go_back();
}

static void build_date_picker(lv_obj_t *tile)
{
    static const char *const NAMES[] = { "Month", "Day", "Year" };
    struct tm tm = picker_start();
    lv_obj_t *row = picker_page(tile, NAMES, on_date_picked);
    lv_obj_set_style_pad_column(row, muse_charm_px(6), 0);
    char months[sizeof(MONTHS) / sizeof(MONTHS[0]) * 4] = "";
    for (int i = 0; i < 12; i++) {
        strlcat(months, MONTHS[i], sizeof(months));
        if (i < 11) strlcat(months, "\n", sizeof(months));
    }
    s_pickers[0] = muse_charm_picker(row, months, true);
    lv_roller_set_selected(s_pickers[0], tm.tm_mon, LV_ANIM_OFF);
    s_pickers[1] = muse_charm_picker(row, numbers(1, 31, "%d"), true);
    lv_roller_set_selected(s_pickers[1], tm.tm_mday - 1, LV_ANIM_OFF);
    s_pickers[2] = muse_charm_picker(row, numbers(PICKER_FIRST_YEAR, PICKER_LAST_YEAR, "%d"), false);
    lv_roller_set_selected(s_pickers[2], LV_CLAMP(0, tm.tm_year + 1900 - PICKER_FIRST_YEAR,
                                                  PICKER_LAST_YEAR - PICKER_FIRST_YEAR), LV_ANIM_OFF);
    fit_days(NULL);
    lv_obj_add_event_cb(s_pickers[0], fit_days, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_pickers[2], fit_days, LV_EVENT_VALUE_CHANGED, NULL);
    muse_charm_picker_activate(s_pickers[1]);
}

static const page_t PICK_DATE = { &s_picker, build_date_picker, &DATE_TIME };
static const page_t PICK_TIME = { &s_picker, build_time_picker, &DATE_TIME };
#endif

/* ---------- Sound ---------- */

static void on_speaker_sw(lv_event_t *e)
{
#if CONFIG_MUSE_CHARM_UI
    muse_vol_mute(!lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
#else
    muse_settings_set_speaker_on(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
#endif
}

#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
static void on_notes_sw(lv_event_t *e)
{
    muse_settings_set_voice_notes(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

#if CONFIG_MUSE_WAKEWORD_ENABLE
/* The listening opt-in, shared with wake.on and the quick menu, and persisted
 * by muse_wakeword_set_enabled. */
static void on_wake_sw(lv_event_t *e)
{
    muse_wakeword_set_enabled(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

#if CONFIG_MUSE_PHOTO_NOTES
static void on_photo_sw(lv_event_t *e)
{
    muse_settings_set_photo_notes(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

/* A drag the slider lost before its release (a card came up, or the list took the touch: PRESS_LOST) saves nothing:
 * the slider goes back to the saved value, and so does what the drag changed live. */
/* A slider's change is done: the end of a drag, or a step of the charm slider's - or +. */
static bool slider_done(lv_event_t *e)
{
    return lv_event_get_code(e) == LV_EVENT_RELEASED || lv_event_get_code(e) == LV_EVENT_READY;
}

static bool drag_lost(lv_event_t *e, lv_obj_t *s, int saved)
{
    if (lv_event_get_code(e) != LV_EVENT_PRESS_LOST) {
        return false;
    }
    lv_slider_set_value(s, saved, LV_ANIM_OFF);
    return true;
}

static void on_volume(lv_event_t *e)
{
    s_vol_live = !drag_lost(e, s_vol_sl, muse_settings_volume()) && !slider_done(e);
    int v = lv_slider_get_value(s_vol_sl);
#if CONFIG_MUSE_CHARM_UI
    char text[8];
    set_text(s_vol_val, muse_vol_label(!v, v, text));
    if (slider_done(e)) {
        muse_vol_set(v);
#else
    set_val(s_vol_val, "%d%%", v);
    if (slider_done(e)) {
        muse_settings_set_volume(v);
#endif
#if CONFIG_MUSE_APP_SPEAKER
        muse_voice_sound(MUSE_SOUND_TAP);
#else
        muse_voice_request_chirp();
#endif
    } else {
        muse_audio_set_volume(v);
    }
}

static void on_gain(lv_event_t *e)
{
    bool lost = drag_lost(e, s_gain_sl, muse_settings_mic_gain() / 3);
    s_gain_live = !lost && !slider_done(e);
    int db = lv_slider_get_value(s_gain_sl) * 3;
    set_val(s_gain_val, "%d dB", db);
    if (slider_done(e)) {
        muse_settings_set_mic_gain(db);
    } else {
        muse_audio_set_mic_gain(lost ? muse_audio_mic_gain() : db);   /* lost: the gain in use before the drag */
    }
}

#if CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_speech_sl, *s_speech_val;

static void on_speech_gain(lv_event_t *e)
{
    drag_lost(e, s_speech_sl, muse_settings_speech_gain() / 3);
    int db = lv_slider_get_value(s_speech_sl) * 3;
    set_val(s_speech_val, "%d dB", db);
    muse_spk_dsp_set_gain(db);
    if (slider_done(e)) muse_settings_set_speech_gain(db);
}
#endif

static void on_bright(lv_event_t *e)
{
    bool lost = drag_lost(e, s_bright_sl, muse_settings_brightness());
    int v = lv_slider_get_value(s_bright_sl);
    set_val(s_bright_val, "%d%%", v);
    if (slider_done(e)) {
        muse_settings_set_brightness(v);
    } else {
        muse_ui_preview_brightness(lost ? -1 : v);   /* lost: the preview ends, the screen's own level as it is */
    }
}

#if CONFIG_MUSE_BOARD_WXM_WG1200
static void on_test_buzzer(lv_event_t *e)
{
    (void)e;
    wg1200_buzzer_beep(80);
}
#endif

static const char *const TEXT_SIZE_NAMES[MUSE_TEXT_SIZES] = {
    "Extra Small", "Small", "Medium", "Large", "Extra Large",
};

static void on_text_size(lv_event_t *e)
{
    drag_lost(e, s_text_sl, muse_settings_text_size());
    int v = lv_slider_get_value(s_text_sl);
    set_text(s_text_val, TEXT_SIZE_NAMES[v]);
    if (slider_done(e)) {
        muse_settings_set_text_size(v);   /* the face picks it up on its next frame */
    }
}

/* Reply text size, under Brightness, on screens whose replies follow it. */
static void text_size_row(lv_obj_t *list)
{
    if (!muse_ui_text_size_applies()) {
        return;
    }
    s_text_sl = slider(list, "Text Size", MUSE_TEXT_XSMALL, MUSE_TEXT_XLARGE, muse_settings_text_size(),
                       &s_text_val, on_text_size);
    set_text(s_text_val, TEXT_SIZE_NAMES[muse_settings_text_size()]);
}

#if CONFIG_MUSE_APP_SPEAKER
static void on_tap_sound_sw(lv_event_t *e)
{
    muse_settings_set_tap_sound(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

/* The mic gain, the live level and how to read it: on Sound, or the charm's Microphone page. */
static void mic_rows(lv_obj_t *list)
{
#if !CONFIG_MUSE_CHARM_UI
    section(list, "Microphone");   /* the charm: the page's own title */
#endif
    s_gain_sl = slider(list, "Mic Gain", 0, MUSE_MIC_GAIN_MAX / 3, muse_settings_mic_gain() / 3, &s_gain_val, on_gain);

    lv_obj_t *meter = lv_obj_create(list);
    lv_obj_remove_style_all(meter);
    lv_obj_set_size(meter, lv_pct(100), LV_SIZE_CONTENT);
#if CONFIG_MUSE_CHARM_UI
    lv_obj_set_style_pad_hor(meter, muse_charm_px(14), 0);   /* as the slider's label */
    lv_obj_set_style_pad_ver(meter, muse_charm_px(8), 0);
#else
    lv_obj_set_style_pad_hor(meter, 8, 0);
#endif
    lv_obj_remove_flag(meter, LV_OBJ_FLAG_SCROLLABLE);
    label(meter, &lv_font_montserrat_16, COLOR_DIM, "Mic Level");
    s_mic_val = label(meter, &lv_font_montserrat_16, COLOR_DIM, "");
    lv_obj_align(s_mic_val, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_mic_bar = lv_bar_create(meter);
#if CONFIG_MUSE_CHARM_UI
    /* Under the labels, as Wear's LinearProgressIndicator: a 4 dp bar on a SurfaceContainer track. */
    lv_obj_set_size(s_mic_bar, lv_pct(100), muse_charm_px(4));
    lv_obj_align(s_mic_bar, LV_ALIGN_TOP_MID, 0,
                 lv_font_get_line_height(lv_obj_get_style_text_font(s_mic_val, 0)) + muse_charm_px(6));
    muse_theme_set_style_bg_color(s_mic_bar, lv_color_hex(MUSE_CHARM_SURFACE), LV_PART_MAIN);
#else
    lv_obj_set_size(s_mic_bar, lv_pct(94), 10);
    lv_obj_align(s_mic_bar, LV_ALIGN_TOP_MID, 0, 26);
    muse_theme_set_style_bg_color(s_mic_bar, lv_color_hex(0x2a2345), LV_PART_MAIN);
#endif
    lv_bar_set_range(s_mic_bar, 0, 60);   /* -70..-10 dBFS */
    lv_obj_set_style_anim_duration(s_mic_bar, 80, 0);
    if (muse_board->epaper) {
        lv_obj_add_flag(meter, LV_OBJ_FLAG_HIDDEN);
    } else {
        note(list, "Speak at arm's length. Aim for green. Lower the gain if the bar turns orange.");
    }
    set_val(s_gain_val, "%d dB", muse_settings_mic_gain() / 3 * 3);
}

#if CONFIG_MUSE_CHARM_UI
static void build_mic_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_micp = page(tile, "Microphone", true, &list);
    mic_rows(list);
}

static const page_t MIC = { &s_micp, build_mic_page, &SOUND };
#endif

static void build_sound_page(lv_obj_t *tile)
{
    lv_obj_t *list;
#if CONFIG_MUSE_BOARD_WXM_WG1200
    s_sound = page(tile, "Sound", true, &list);
    s_spk_sw = switch_row(list, "Buzzer", muse_settings_speaker_on(), on_speaker_sw);
    button(list, "Test Buzzer", COLOR_ACCENT, on_test_buzzer, NULL);
    note(list, "WG1200 uses a piezo/magnetic buzzer (B1 on PCA9535 IO1_5) for UI alerts and has no hardware microphone.");
    return;
#endif
    s_sound = page(tile, "Sound", true, &list);
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
    s_notes_sw = switch_row(list, "Voice Notes", muse_settings_voice_notes(), on_notes_sw);
    note(list, "Off: hold yellow to talk live, release to listen; blue ends the call. On: hold yellow to send a voice note. Applies to the next call.");
#endif
    if (muse_board->audio_init) {
        s_spk_sw = switch_row(list, "Speaker", muse_settings_speaker_on(), on_speaker_sw);
        /* Muted shows here too, before the
         * switch, for as long as it lasts: the top row's glyph at its size
         * on the home layout, else the font's mute symbol. */
        lv_obj_t *row = lv_obj_get_parent(s_spk_sw);
        int ink_h = muse_home_top_h();
        const lv_image_dsc_t *ink = ink_h ? muse_icon_ink(MUSE_ICON_VOLUME_OFF, ink_h) : NULL;
        if (ink) {
            s_spk_mute = lv_image_create(row);
            lv_image_set_src(s_spk_mute, ink);
            lv_obj_set_style_image_recolor(s_spk_mute, lv_color_hex(COLOR_TEXT), 0);
            lv_obj_set_style_image_recolor_opa(s_spk_mute, LV_OPA_COVER, 0);
        } else {
            s_spk_mute = label(row, &lv_font_montserrat_20, COLOR_TEXT, LV_SYMBOL_MUTE);
        }
        lv_obj_remove_flag(s_spk_mute, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_to_index(s_spk_mute, lv_obj_get_index(s_spk_sw));
        lv_obj_set_flag(s_spk_mute, LV_OBJ_FLAG_HIDDEN,
                        !muse_vol_muted(muse_settings_speaker_on(), muse_settings_volume()));
        s_vol_sl = slider(list, "Volume", 0, 100, muse_settings_volume(), &s_vol_val, on_volume);
    }
#if CONFIG_MUSE_CHARM_UI
    s_mic_row = NULL;
    group(icon_row(list, MUSE_ICON_MIC, "Microphone", &s_mic_row, on_nav, (void *)&MIC));
#else
    mic_rows(list);
#endif

#if CONFIG_MUSE_APP_SPEAKER
    switch_row(list, "Tap Sound", muse_settings_tap_sound(), on_tap_sound_sw);
#endif
#if CONFIG_MUSE_WAKEWORD_ENABLE
    s_wake_sw = switch_row(list, "Wake Word", muse_wakeword_enabled(), on_wake_sw);
    note(list, "Say \"Hey Muse\" to start a voice note.");
#endif
#if CONFIG_MUSE_PHOTO_NOTES
    switch_row(list, "Photo with Voice Notes", muse_settings_photo_notes(), on_photo_sw);
    note(list, "Hold the talk button to send a photo with your voice note.");
#endif
    if (s_vol_val) set_val(s_vol_val, "%d%%", muse_settings_volume());
}

static void tick_mic(void);

static void tick_sound(void)
{
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
    lv_obj_set_state(s_notes_sw, LV_STATE_CHECKED, muse_settings_voice_notes());
#endif
    bool on = CHARM_OR(!muse_vol_is_muted(), muse_settings_speaker_on());   /* also toggled from the face, the phone and the console */
    if (s_spk_sw && on != lv_obj_has_state(s_spk_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_spk_sw, LV_STATE_CHECKED, on);
    }
#if CONFIG_MUSE_WAKEWORD_ENABLE
    bool wake_on = muse_wakeword_enabled();   /* also toggled by the menu, serial, wakeword.disable */
    if (s_wake_sw && wake_on != lv_obj_has_state(s_wake_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_wake_sw, LV_STATE_CHECKED, wake_on);
    }
#endif
    if (s_spk_mute) {   /* muted for as long as it lasts */
        bool muted = muse_vol_muted(on, muse_settings_volume());
        if (muted == lv_obj_has_flag(s_spk_mute, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_flag(s_spk_mute, LV_OBJ_FLAG_HIDDEN, !muted);
            ESP_LOGI("muse_settings_ui", "Sound page: muted icon %s", muted ? "on" : "off");
        }
    }
    /* The level follows a change made elsewhere (the phone, the console, a
     * key), except while a finger is on the slider. */
#if CONFIG_MUSE_CHARM_UI
    if (s_vol_sl && !lv_obj_has_state(s_vol_sl, LV_STATE_PRESSED)) {
        char text[8];
        set_text(s_vol_val, muse_vol_label(!on, muse_settings_volume(), text));
        if (on || lv_slider_get_value(s_vol_sl)) lv_slider_set_value(s_vol_sl, muse_settings_volume(), LV_ANIM_OFF);   /* else drawn to 0 */
    }
#else
    if (s_vol_sl && !lv_obj_has_state(s_vol_sl, LV_STATE_PRESSED) &&
        lv_slider_get_value(s_vol_sl) != muse_settings_volume()) {
        lv_slider_set_value(s_vol_sl, muse_settings_volume(), LV_ANIM_OFF);
        set_val(s_vol_val, "%d%%", muse_settings_volume());
    }
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
    return;
#endif
#if CONFIG_MUSE_CHARM_UI
    set_val(s_mic_row, "%d dB", muse_settings_mic_gain() / 3 * 3);
#else
    tick_mic();
#endif
}

static void tick_mic(void)
{
    if (muse_board->epaper) return;
    float db = muse_voice_monitor_db();
    int v = (int)(db + 70.0f);
    v = v < 0 ? 0 : (v > 60 ? 60 : v);
    lv_bar_set_value(s_mic_bar, v, LV_ANIM_ON);
    uint32_t color = db > -12.0f ? COLOR_WARN : (db > -30.0f ? COLOR_OK : COLOR_ACCENT);
    muse_theme_set_style_bg_color(s_mic_bar, lv_color_hex(color), LV_PART_INDICATOR);
    set_val(s_mic_val, "%d dBFS", (int)db);
}

/* ---------- Display (brightness and the screen timeout) ---------- */

static void tick_sleep(void);
#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_CHARM_UI
static lv_obj_t *s_gestures_value;
#endif

static void tick_rotation(void)
{
    if (!s_rot_checks[0]) {
        return;
    }
    bool fixed = true;
#if CONFIG_MUSE_AUTO_ROTATE
    fixed = !muse_settings_rotation_auto();
    set_check(s_rot_auto_check, !(fixed));
#endif
    for (int i = 0; i < 4; i++) {   /* the turn it runs, which a panel that refused the saved one leaves upright */
        set_check(s_rot_checks[i], fixed && i == muse_ui_rotation());
    }
}

#if CONFIG_MUSE_AUTO_ROTATE
static void on_rotation_auto(lv_event_t *e)
{
    (void)e;
    muse_settings_set_rotation_auto(true);   /* the next sample turns the screen (muse_motion.c) */
    tick_rotation();
}
#endif

static void rotation_popup_close(void)
{
    if (s_rot_popup) {
        lv_obj_delete(s_rot_popup);
        s_rot_popup = s_rot_btn_lbl = NULL;
    }
}

/* A touch released on target as LVGL would find it now: nothing touchable (a setup or update card, the sleep cover,
 * the passcode) came over it during the press. True for an event that isn't a touch's. */
static bool released_on(lv_obj_t *target)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) {
        return true;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_obj_t *hit = lv_indev_search_obj(lv_layer_sys(), &p);
    hit = hit ? hit : lv_indev_search_obj(lv_layer_top(), &p);
    hit = hit ? hit : lv_indev_search_obj(lv_screen_active(), &p);
    while (hit && hit != target) {
        hit = lv_obj_get_parent(hit);
    }
    return hit && lv_obj_is_visible(target);
}

/* Nothing has come over the popup: no card asking for a press or a code, no dark screen, no lock, no phone's video
 * on the panel. A finger held through one of them still reaches the button when it lifts. */
static bool rotation_popup_on_show(void)
{
#if CONFIG_MUSE_VIDEO
    if (muse_video_is_open()) {
        return false;
    }
#endif
    return !muse_ui_card_shown() && !muse_state_asleep() && !muse_passcode_locked();
}

static void on_rotation_confirm(lv_event_t *e)
{
    if (!rotation_popup_on_show() || !released_on(lv_event_get_current_target(e))) {
        return;
    }
    if (muse_settings_set_rotation(s_rot_pending) != ESP_OK) {
        set_text(s_rot_btn_lbl, "Not saved");   /* a restart now wouldn't apply it */
        return;
    }
    set_text(s_rot_btn_lbl, "Restarting...");
    muse_settings_ui_restart();
}

static void on_rotation_cancel(lv_event_t *e)
{
    (void)e;
    rotation_popup_close();
}

static void on_rotation_choice(lv_event_t *e)
{
    int q = (int)(intptr_t)lv_event_get_user_data(e);
#if CONFIG_MUSE_AUTO_ROTATE
    /* A fixed turn: Auto off, and the screen turns now (no restart). */
    muse_settings_set_rotation_auto(false);
    if (muse_settings_set_rotation(q) == ESP_OK && q != muse_ui_rotation()) {
        muse_ui_set_rotation_live(q);
    }
    tick_rotation();
    return;
#endif
    if (q == muse_ui_rotation() && q == muse_settings_rotation()) {
        return;   /* (a saved turn the panel refused at boot can be confirmed again) */
    }
    s_rot_pending = q;
    rotation_popup_close();
    static const char *const PHRASES[] = { "held upright", "turned 90\xc2\xb0 clockwise", "turned upside down",
                                           "turned 90\xc2\xb0 counterclockwise" };
    char prompt[128];
    snprintf(prompt, sizeof(prompt), "Restart with the charm %s?", PHRASES[q]);
    /* A modal over the Display page, freed with it; the dim layer takes every touch outside the card,
     * and the screen's own overlays (the sleep cover, the passcode) stay above it. */
    s_rot_popup = lv_obj_create(s_rotation);
    lv_obj_remove_style_all(s_rot_popup);
    lv_obj_set_size(s_rot_popup, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_rot_popup, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_rot_popup, LV_OPA_70, 0);
    lv_obj_add_flag(s_rot_popup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_rot_popup, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *box = lv_obj_create(s_rot_popup);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, s_list_w < 320 ? s_list_w : 320, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(box, 16, 0);
    lv_obj_set_style_pad_row(box, 10, 0);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    muse_theme_set_style_bg_color(box, lv_color_hex(COLOR_CARD), 0);
    muse_theme_set_style_border_color(box, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *msg = note(box, prompt);
    muse_theme_set_style_text_color(msg, lv_color_hex(COLOR_TEXT), 0);
    button(box, LV_SYMBOL_REFRESH "  Restart to Rotate", COLOR_OK, on_rotation_confirm, &s_rot_btn_lbl);
    button(box, "Cancel", COLOR_TEXT, on_rotation_cancel, NULL);
}

static void on_sleep_choice(lv_event_t *e)
{
    int secs = SLEEP_CHOICES[(int)(intptr_t)lv_event_get_user_data(e)];
    muse_settings_set_sleep_s(secs);
    tick_sleep();
}

#if CONFIG_MUSE_AMBIENT
static void on_standby_choice(lv_event_t *e)
{
    muse_settings_set_standby((int)(intptr_t)lv_event_get_user_data(e));
    tick_sleep();
}
#else
static void on_charged_choice(lv_event_t *e)
{
    muse_settings_set_sleep_when_charged((intptr_t)lv_event_get_user_data(e) == 0);
    tick_sleep();
}
#endif

static void on_sleep_now(lv_event_t *e)
{
    (void)e;
    muse_state_set_asleep(true);
}

#if CONFIG_MUSE_MOTION_GESTURES
static void on_lift_sw(lv_event_t *e)
{
    muse_settings_set_lift_wake(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

#if CONFIG_MUSE_BOARD_WAVESHARE_S3_216
static void on_tap_wake_sw(lv_event_t *e)
{
    muse_settings_set_tap_wake(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

static void on_face_quiet_sw(lv_event_t *e)
{
    muse_settings_set_face_down_quiet(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

static void build_timeout(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_timeout = page(tile, "Screen Timeout", true, &list);
    for (int i = 0; i < SLEEP_COUNT; i++) {
        s_sleep_rows[i] = choice_row(list, SLEEP_NAMES[i], &s_sleep_checks[i], on_sleep_choice, (void *)(intptr_t)i);
    }
    group(button(list, LV_SYMBOL_EYE_CLOSE "  Sleep Now", COLOR_ACCENT, on_sleep_now, NULL));
    s_chg_shown = -1;
#if !CONFIG_MUSE_AMBIENT
    if (muse_board->charged != MUSE_CHARGED_NONE) {
        section(list, "Sleep When Charged");
        for (int i = 0; i < 2; i++) {
            s_chg_rows[i] = choice_row(list, CHARGED_NAMES[i], &s_chg_checks[i], on_charged_choice, (void *)(intptr_t)i);
        }
        note(list, muse_board->charged == MUSE_CHARGED_DONE
                       ? "Choose Never to keep the screen on at full charge until you unplug."
                       : "Choose Never to keep the screen on while plugged in at 90% or more.");
    }
#endif
}

static const page_t TIMEOUT = { &s_timeout, build_timeout, &SLEEP };

#if CONFIG_MUSE_AMBIENT
/* The clock's brightness, in steps that look alike: a dark room needs far less than a lit one. */
static const uint8_t STANDBY_BRIGHTNESS[] = { 2, 5, 10, 15, 25, 40, 60, 80, 100 };
#define STANDBY_SHOW_MS 1500   /* the screen stays at a new one */

static int standby_step(void)
{
    int i = 0;
    while (STANDBY_BRIGHTNESS[i] < muse_settings_standby_brightness()) i++;
    return i;
}

static void on_standby_shown(lv_timer_t *t)
{
    (void)t;
    muse_ui_preview_brightness(-1);
}

/* The screen shows it for a moment: the clock itself isn't here to see. */
static void on_standby_bright(lv_event_t *e)
{
    static lv_timer_t *shown;
    bool lost = drag_lost(e, s_standby_bright, standby_step());
    int pct = STANDBY_BRIGHTNESS[lv_slider_get_value(s_standby_bright)];
    set_val(s_standby_bright_val, "%d%%", pct);
    if (slider_done(e)) muse_settings_set_standby_brightness(pct);
    muse_ui_preview_brightness(lost ? -1 : pct);
    if (!shown) {
        shown = lv_timer_create(on_standby_shown, STANDBY_SHOW_MS, NULL);
        lv_timer_set_auto_delete(shown, false);
    }
    lv_timer_set_repeat_count(shown, 1);
    lv_timer_reset(shown);
    lv_timer_resume(shown);
}

static void on_standby_red(lv_event_t *e)
{
    muse_settings_set_standby_red(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void build_standby(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_standby = page(tile, "Standby Clock", true, &list);
    for (int i = 0; i < MUSE_STANDBY_COUNT; i++) {
        choice_row(list, STANDBY_NAMES[i], &s_standby_checks[i], on_standby_choice, (void *)(intptr_t)i);
    }
    note(list, "Shows a dim clock instead of turning the screen off. Always uses much more battery.");
    s_standby_bright = slider(list, "Brightness", 0, sizeof(STANDBY_BRIGHTNESS) - 1, standby_step(), &s_standby_bright_val,
                              on_standby_bright);
    set_val(s_standby_bright_val, "%d%%", muse_settings_standby_brightness());
    switch_row(list, "Red at Night", muse_settings_standby_red(), on_standby_red);
    char hours[72];
    snprintf(hours, sizeof(hours), "From %d%s to %d%s. Red light disturbs eyes in the dark least.",
             MUSE_STANDBY_NIGHT_FROM - (muse_clock_24h() ? 0 : 12), muse_clock_24h() ? ":00" : " PM",
             MUSE_STANDBY_NIGHT_TO, muse_clock_24h() ? ":00" : " AM");
    note(list, hours);
}

static const page_t STANDBY = { &s_standby, build_standby, &SLEEP };
#endif

static void build_rotation(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_rotation = page(tile, "Rotation", true, &list);
    if (muse_board->set_rotation) {
#if CONFIG_MUSE_AUTO_ROTATE
        choice_row(list, "Auto", &s_rot_auto_check, on_rotation_auto, NULL);
#endif
        for (int i = 0; i < 4; i++) {
            choice_row(list, ROTATION_NAMES[i], &s_rot_checks[i], on_rotation_choice, (void *)(intptr_t)i);
        }
        tick_rotation();
    }
}

static const page_t ROTATION = { &s_rotation, build_rotation, &SLEEP };

#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_BOARD_WAVESHARE_S3_216
static const page_t GESTURES;
static lv_obj_t *s_calibration_status;

static void calibrate(lv_event_t *e)
{
    (void)e;
    muse_motion_calibrate(false);
}

static void clear_level(lv_event_t *e)
{
    (void)e;
    go_back();
    muse_motion_calibrate(true);
}

static void ask_clear_level(lv_event_t *e)
{
    (void)e;
    confirm_action("Clear Offsets?", NULL, "Clear", clear_level);
}

#if CONFIG_MUSE_CHARM_UI
/* A bubble level: the bubble rises toward the higher edge, the tilt's share of LEVEL_RANGE_DEG of the way to the
 * dial's rim, and turns Primary within LEVEL_OK_DEG of flat. Sizes in dp. */
#define LEVEL_DIAL 136
#define LEVEL_BUBBLE 28
#define LEVEL_RANGE_DEG 10.0f
#define LEVEL_OK_DEG 1.0f
static lv_obj_t *s_level_dial, *s_level_bubble, *s_level_angle;

static lv_obj_t *level_disc(lv_obj_t *parent, int dp, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, muse_charm_px(dp), muse_charm_px(dp));
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(o);
    return o;
}

static void level_line(lv_obj_t *dial, bool vertical)
{
    lv_obj_t *l = lv_obj_create(dial);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, vertical ? muse_charm_px(1) : lv_pct(100), vertical ? lv_pct(100) : muse_charm_px(1));
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, lv_color_hex(MUSE_CHARM_SURFACE_HIGH), 0);
    lv_obj_center(l);
}

static void on_level_timer(lv_timer_t *t)
{
    if (!lv_obj_is_visible(s_level_dial)) {
        lv_timer_pause(t);
        return;
    }
    muse_motion_view();
    muse_motion_sample_t a;
    muse_motion_tilt(&a);
    /* The sample's frame is the screen held upright: right and up as the screen shows them now. */
    int right, up;
    switch (muse_ui_rotation()) {
    case 1: right = a.y, up = -a.x; break;
    case 2: right = -a.x, up = -a.y; break;
    case 3: right = -a.y, up = a.x; break;
    default: right = a.x, up = a.y; break;
    }
    float plane = sqrtf((float)right * right + (float)up * up);
    float deg = atan2f(plane, (float)a.z) * 180.0f / (float)M_PI;
    float travel = (muse_charm_px(LEVEL_DIAL) - muse_charm_px(LEVEL_BUBBLE)) / 2.0f;
    float r = deg >= LEVEL_RANGE_DEG ? travel : travel * deg / LEVEL_RANGE_DEG;
    int x = plane > 0 ? (int)lroundf(r * right / plane) : 0;
    int y = plane > 0 ? (int)lroundf(-r * up / plane) : 0;
    if (lv_obj_get_x_aligned(s_level_bubble) != x || lv_obj_get_y_aligned(s_level_bubble) != y) {
        lv_obj_align(s_level_bubble, LV_ALIGN_CENTER, x, y);
    }
    bool level = deg < LEVEL_OK_DEG;
    lv_color_t bubble = lv_color_hex(level ? MUSE_CHARM_PRIMARY : MUSE_CHARM_OUTLINE);
    if (!lv_color_eq(lv_obj_get_style_bg_color(s_level_bubble, 0), bubble)) {
        lv_obj_set_style_bg_color(s_level_bubble, bubble, 0);
    }
    char text[16];
    snprintf(text, sizeof(text), "%.1f\u00b0", (double)deg);
    set_text(s_level_angle, muse_motion_active() ? text : "\u2014");
}

static void build_level(lv_obj_t *list)
{
    lv_obj_t *box = lv_obj_create(list);   /* the dial's row: centred, with a gap under it */
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, lv_pct(100), muse_charm_px(LEVEL_DIAL + 8));
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_level_dial = level_disc(box, LEVEL_DIAL, MUSE_CHARM_SURFACE);
    lv_obj_align(s_level_dial, LV_ALIGN_TOP_MID, 0, 0);
    level_line(s_level_dial, false);
    level_line(s_level_dial, true);
    lv_obj_t *ring = level_disc(s_level_dial, LEVEL_BUBBLE + 8, MUSE_CHARM_SURFACE);   /* where level is */
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ring, muse_charm_px(1), 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(MUSE_CHARM_OUTLINE), 0);
    s_level_bubble = level_disc(s_level_dial, LEVEL_BUBBLE, MUSE_CHARM_OUTLINE);
    s_level_angle = label(list, s_font_title, MUSE_CHARM_ON_SURFACE, "");
    lv_obj_set_style_text_align(s_level_angle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_level_angle, lv_pct(100));
    s_level_timer = lv_timer_create(on_level_timer, 50, NULL);   /* the sensor's 20 Hz */
}
#endif

static void build_calibration(lv_obj_t *tile)
{
    lv_obj_t *list;
#if CONFIG_MUSE_CHARM_UI
    s_calibration = page(tile, "Calibrate Motion", true, &list);
    build_level(list);
    s_calibration_status = note(list, "");
    muse_charm_main_button(button(list, "Calibrate", COLOR_ACCENT, calibrate, NULL), true);
    group(button(list, "Clear Offsets", COLOR_DANGER, ask_clear_level, NULL));
#else
    s_calibration = page(tile, "Motion", true, &list);
    note(list, "Place the charm on a level surface, screen facing up, for one second.");
    button(list, "Calibrate", COLOR_ACCENT, calibrate, NULL);
    s_calibration_status = note(list, "");
    button(list, "Clear Offsets", COLOR_DANGER, ask_clear_level, NULL);
#endif
}

static const page_t CALIBRATION = { &s_calibration, build_calibration, &GESTURES };
#endif

#if CONFIG_MUSE_MOTION_GESTURES
static void build_gestures(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_gestures = page(tile, "Gestures", true, &list);
    switch_row(list, "Lift to Wake", muse_settings_lift_wake(), on_lift_sw);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_216
    switch_row(list, "Tap to Wake on Battery", muse_settings_tap_wake(), on_tap_wake_sw);
#endif
    switch_row(list, CHARM_OR("Flip to Mute", "Face-Down Quiet"), muse_settings_face_down_quiet(), on_face_quiet_sw);
    note(list, "Turn the screen face up to restore sound. Motion controls use more battery.");
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_216
    lv_obj_t *how;
    row(list, NULL, "Calibrate Motion", &how, on_nav, (void *)&CALIBRATION);
    set_text(how, "Lay flat, face up");
#endif
}

static const page_t GESTURES = { &s_gestures, build_gestures, &SLEEP };
#endif

static void on_character_choice(lv_event_t *e)
{
    int index = (intptr_t)lv_event_get_user_data(e);
    if (index != muse_character_shown()) muse_character_select(index);
}

static void remove_character(lv_event_t *e)
{
    (void)e;
    muse_character_remove();
    go_back();
}

static void ask_remove_character(lv_event_t *e)
{
    (void)e;
    char name[MUSE_CHARACTER_NAME_MAX];
    if (muse_passcode_guest_blocks() || !muse_character_name(muse_character_shown(), name)) return;
    confirm_action("Remove Avatar?", name, "Remove", remove_character);
}

static void build_character(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_character = page(tile, "Avatar", true, &list);
    s_character_list = column(list);
    s_characters = 0;
}

static const page_t CHARACTER = { &s_character, build_character, &SLEEP };

/* Lists them again once another one shows, or one came or went. */
static void tick_character(void)
{
    char name[MUSE_CHARACTER_NAME_MAX];
    int shown = muse_character_shown();
    if (shown == s_character_checked && s_characters && muse_character_name(s_characters - 1, name) && !muse_character_name(s_characters, name)) return;
    s_character_checked = shown;
    lv_obj_clean(s_character_list);
    for (s_characters = 0; muse_character_name(s_characters, name); s_characters++) {
        lv_obj_t *check;
        choice_row(s_character_list, name, &check, on_character_choice, (void *)(intptr_t)s_characters);
        set_check(check, s_characters == shown);
    }
    if (shown && muse_character_name(shown, name)) {
        char text[MUSE_CHARACTER_NAME_MAX + 8];
        snprintf(text, sizeof(text), "Remove %s", name);
        group(button(s_character_list, text, COLOR_DANGER, ask_remove_character, NULL));
    }
}

#if CONFIG_MUSE_CHARM_UI
static void on_reduce_motion_sw(lv_event_t *e)
{
    muse_settings_set_reduce_motion(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
#endif

static void build_sleep_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_sleep = page(tile, "Display", true, &list);
    s_sleep_shown = -1;
    if (!muse_board->epaper) {
        s_bright_sl = slider(list, "Brightness", muse_settings_brightness_min(), 100, muse_settings_brightness(), &s_bright_val,
                             on_bright);
        set_val(s_bright_val, "%d%%", muse_settings_brightness());
        text_size_row(list);
    }
    group(row(list, NULL, "Screen Timeout", &s_timeout_value, on_nav, (void *)&TIMEOUT));
#if CONFIG_MUSE_AMBIENT
    row(list, NULL, "Standby Clock", &s_standby_value, on_nav, (void *)&STANDBY);
#endif
    if (muse_board->set_rotation) {
        s_rotation_row = row(list, NULL, "Rotation", &s_rotation_value, on_nav, (void *)&ROTATION);
    }
#if CONFIG_MUSE_MOTION_GESTURES
    row(list, NULL, "Gestures", CHARM_OR(&s_gestures_value, NULL), on_nav, (void *)&GESTURES);
#endif
    if (muse_character_name) {
        row(list, NULL, "Avatar", &s_character_value, on_nav, (void *)&CHARACTER);
    }
#if CONFIG_MUSE_CHARM_UI
    switch_row(list, "Reduce Motion", muse_settings_reduce_motion(), on_reduce_motion_sw);
#endif
}

static const char *sleep_name(int secs)
{
    for (int i = 0; i < SLEEP_COUNT; i++) {
        if (SLEEP_CHOICES[i] == secs) {
            return SLEEP_SHORT[i];
        }
    }
    static char custom[16];
    snprintf(custom, sizeof(custom), "%d s", secs);
    return custom;
}

static void tick_sleep(void)
{
    int cur = muse_settings_sleep_s();
    if (s_current == s_sleep) {
        set_text(s_timeout_value, sleep_name(cur));
#if CONFIG_MUSE_AMBIENT
        set_text(s_standby_value, STANDBY_NAMES[muse_settings_standby()]);
#endif
        if (muse_board->set_rotation) {
            int rotation = muse_ui_rotation();
            const char *name = ROTATION_NAMES[rotation];
            if (!stacked_rows() && rotation == 3) name = "90° Left";
#if CONFIG_MUSE_AUTO_ROTATE
            if (muse_settings_rotation_auto()) name = "Auto";
#endif
            set_text(s_rotation_value, name);
        }
#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_CHARM_UI
        int on = muse_settings_lift_wake() + muse_settings_tap_wake() + muse_settings_face_down_quiet();
        if (on) set_val(s_gestures_value, "%d on", on);
        else set_text(s_gestures_value, "Off");
#endif
        char name[MUSE_CHARACTER_NAME_MAX];
        if (s_character_value && muse_character_name(muse_character_shown(), name)) set_text(s_character_value, name);
        return;
    }
#if CONFIG_MUSE_AMBIENT
    if (s_current == s_standby) {
        for (int i = 0; i < MUSE_STANDBY_COUNT; i++) set_check(s_standby_checks[i], i == muse_settings_standby());
        return;
    }
#endif
    if (s_current != s_timeout) return;
    for (int i = 0; i < SLEEP_COUNT; i++) {
        set_check(s_sleep_checks[i], SLEEP_CHOICES[i] == cur);
        if (muse_board->epaper && cur != s_sleep_shown) {
            muse_theme_set_style_bg_color(s_sleep_rows[i],
                                      lv_color_hex(SLEEP_CHOICES[i] == cur ? COLOR_CARD_PRESSED : COLOR_CARD), 0);
        }
    }
    s_sleep_shown = cur;
    if (muse_board->charged == MUSE_CHARGED_NONE || !s_chg_checks[0]) {
        return;
    }
    int chg = muse_settings_sleep_when_charged() ? 0 : 1;
    for (int i = 0; i < 2; i++) {
        set_check(s_chg_checks[i], i == chg);
        if (muse_board->epaper && chg != s_chg_shown) {
            lv_obj_set_style_bg_color(s_chg_rows[i], lv_color_hex(i == chg ? COLOR_CARD_PRESSED : COLOR_CARD), 0);
        }
    }
    s_chg_shown = chg;
}

/* ---------- Home Screen (the face picker's own page, never under Display) ---------- */

/* The face picker first: Pixel Muse, or the avatar face
 * named after the Muse ("My Muse" until its name is known). Then, only while
 * the avatar face is picked, its Size (the Home Screen setting):
 * Large or Small, a tap switching between them. On boards with the avatar
 * face (muse_link_face_available). */
static lv_obj_t *s_face_rows[2], *s_face_checks[2], *s_face_avatar_lbl, *s_face_size, *s_face_size_val;

static void tick_face(void);

static void on_face_choice(lv_event_t *e)
{
    muse_link_face_pick((intptr_t)lv_event_get_user_data(e) != 0);
    tick_face();
}

static void on_face_size(lv_event_t *e)
{
    (void)e;
    muse_link_face_size_set(!muse_link_face_size_small());
    tick_face();
}

static void build_face_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_facep = page(tile, "Home Screen", true, &list);
    s_face_rows[0] = choice_row(list, "Pixel Muse", &s_face_checks[0], on_face_choice, (void *)(intptr_t)0);
    char name[48];
    muse_link_face_label(name, sizeof(name));
    s_face_rows[1] = choice_row(list, name, &s_face_checks[1], on_face_choice, (void *)(intptr_t)1);
    s_face_avatar_lbl = row_label(s_face_rows[1]);
    s_face_size = row(list, NULL, "Size", &s_face_size_val, on_face_size, NULL);
    group(s_face_size);
}

static void tick_face(void)
{
    if (!s_facep) {
        return;
    }
    bool avatar = muse_link_face_avatar_picked();
    set_check(s_face_checks[0], !(avatar));
    set_check(s_face_checks[1], avatar);
    char name[48];
    muse_link_face_label(name, sizeof(name));
    set_text(s_face_avatar_lbl, name);
    lv_obj_set_flag(s_face_size, LV_OBJ_FLAG_HIDDEN, !avatar);   /* the avatar face's own option */
    set_text(s_face_size_val, muse_link_face_size_small() ? "Small" : "Large");
}

/* ---------- Talk (screen, button or both) ---------- */

static const char *const TALK_NAMES[] = { "Screen and Button", "Screen Only", "Button Only" };
static lv_obj_t *s_talk_checks[3], *s_haptics_sw;

static void tick_talk(void)
{
    muse_talk_mode_t mode = muse_settings_talk_mode();
    for (int i = 0; i < 3; i++) {
        set_check(s_talk_checks[i], (int)mode == i);
    }
    if (s_haptics_sw && muse_settings_haptics() != lv_obj_has_state(s_haptics_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_haptics_sw, LV_STATE_CHECKED, muse_settings_haptics());
    }
}

static void on_talk_choice(lv_event_t *e)
{
    muse_settings_set_talk_mode((muse_talk_mode_t)(intptr_t)lv_event_get_user_data(e));
    tick_talk();
}

static void on_haptics_sw(lv_event_t *e)
{
    muse_settings_set_haptics(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void build_talk_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_talk = page(tile, "Talk", true, &list);
    for (int i = 0; i < 3; i++) {
        choice_row(list, TALK_NAMES[i], &s_talk_checks[i], on_talk_choice, (void *)(intptr_t)i);
    }
    char text[128];
    snprintf(text, sizeof(text), "Hold Muse on the screen, or the %s button, to talk.", muse_board->talk_button);
    note(list, text);
    if (muse_board->buzz) {
        s_haptics_sw = switch_row(list, "Vibrate to Talk", muse_settings_haptics(), on_haptics_sw);
        note(list, "Buzzes when Muse starts listening.");
    }
    tick_talk();
}

/* ---------- Passcode ---------- */

/* Settings > Passcode: off, one card, "Turn Passcode On"; on, the switch,
 * Change passcode and Lock (Screen off / After 5 min). Turning it on,
 * changing it and turning it off run on the passcode's keypad (muse_passcode_ui.c); Change and Turn off
 * ask for the current code first. */
static lv_obj_t *s_pass_on, *s_pass_sw, *s_pass_change, *s_pass_lock, *s_pass_lock_val;
static lv_obj_t *s_pass_lock_rows[2], *s_pass_lock_checks[2];
static void build_pass_page(lv_obj_t *tile);
static void build_pass_lock_page(lv_obj_t *tile);
static const page_t PASS = { &s_passp, build_pass_page, NULL };
static const page_t PASS_LOCK = { &s_pass_lockp, build_pass_lock_page, &PASS };

/* A label that fits beside the icon on a card, else the short one. */
static const char *fit_label(const char *full, const char *shorter)
{
    if (stacked_rows()) {
        return full;   /* it wraps */
    }
    lv_point_t sz;
    lv_text_get_size(&sz, full, s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x <= s_list_w - 2 * s_pad - s_icon_px - s_icon_gap ? full : shorter;
}

/* A value that fits beside its label (at most 130 s), else the short one. */
static const char *fit_value(const char *label_text, const char *full, const char *shorter)
{
    if (stacked_rows()) {
        return full;   /* on its own line under the label */
    }
    lv_point_t lw, vw;
    lv_text_get_size(&lw, label_text, s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&vw, full, s_font_value, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int vgap = pr(0.6 * s_icon_gap) > 6 ? pr(0.6 * s_icon_gap) : 6;
    int room = s_list_w - 2 * s_pad - s_icon_px - s_icon_gap - lw.x - vgap;
    return vw.x <= room && vw.x <= s_value_w ? full : shorter;
}

static const char *pass_lock_name(muse_pass_lock_t m)
{
    return m == MUSE_PASS_LOCK_AFTER_5_MIN ? fit_value("Lock", "After 5 Minutes", "5 min") : fit_value("Lock", "Screen Off", "Sleep");
}

/* The page again, as the passcode now is (on, off). */
static void pass_rebuild(bool changed)
{
    if (!changed || !s_passp || s_current != s_passp) {
        if (s_pass_sw) lv_obj_set_state(s_pass_sw, LV_STATE_CHECKED, muse_passcode_on());
        return;
    }
    lv_obj_t *old = s_passp;
    s_passp = NULL;
    build_pass_page(s_tile);
    show_from(s_passp, MUSE_CHARM_STAY);   /* the same page: no slide */
    drop(old);
}

static void on_pass_on(lv_event_t *e)
{
    (void)e;
    muse_passcode_ui_flow(MUSE_PASS_FLOW_SETUP, pass_rebuild);
}

static void on_pass_change(lv_event_t *e)
{
    (void)e;
    muse_passcode_ui_flow(MUSE_PASS_FLOW_CHANGE, pass_rebuild);
}

static void on_pass_sw(lv_event_t *e)
{
    if (!lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)) {
        lv_obj_add_state(s_pass_sw, LV_STATE_CHECKED);   /* off only once the current code is entered */
        muse_passcode_ui_flow(MUSE_PASS_FLOW_OFF, pass_rebuild);
    }
}

static void on_guest(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_ui_guest_start()) muse_ui_show_face();
}

static void on_keep_unlocked_sw(lv_event_t *e)
{
    muse_settings_set_keep_unlocked(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void build_pass_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_passp = page(tile, "Passcode", true, &list);
    s_pass_on = s_pass_sw = s_pass_change = s_pass_lock = s_pass_lock_val = NULL;
    if (!muse_passcode_on()) {
        s_pass_on = icon_row(list, MUSE_ICON_LOCK, CHARM_OR("Set Passcode", "Turn Passcode On"), NULL, on_pass_on, NULL);
        if (!stacked_rows()) {
            muse_settings_ui_card_fit(s_pass_on, s_list_w, 0);   /* a stacked row's label wraps */
        }
        return;
    }
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *c = card(list, true);
    muse_charm_icon(c, MUSE_CHARM_ICON_LOCK, COLOR_ACCENT);
    lv_obj_set_flex_grow(label(c, s_font_label, COLOR_TEXT, "Passcode"), 1);
    s_pass_sw = lv_switch_create(c);
    lv_obj_add_state(s_pass_sw, LV_STATE_CHECKED);
    muse_charm_switch(c, s_pass_sw);
    lv_obj_add_event_cb(s_pass_sw, on_pass_sw, LV_EVENT_VALUE_CHANGED, NULL);
#else
    lv_obj_t *c = card(list, false);
    muse_icon_create(c, MUSE_ICON_LOCK, s_icon_px, COLOR_ACCENT);
    lv_obj_t *t = label(c, stacked_rows() ? &lv_font_montserrat_16 : s_font_label, COLOR_TEXT, "Passcode");
    lv_obj_set_flex_grow(t, 1);
    if (!stacked_rows()) {
        center_row_caps(t, NULL, s_icon_px);
    }
    s_pass_sw = lv_switch_create(c);
    lv_obj_set_size(s_pass_sw, 60, 32);
    lv_obj_set_style_bg_color(s_pass_sw, lv_color_hex(0x3a3358), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_pass_sw, lv_color_hex(COLOR_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_state(s_pass_sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_pass_sw, on_pass_sw, LV_EVENT_VALUE_CHANGED, NULL);
    if (stacked_rows()) {
        card_grows(c, 48);
        wraps(t, 1);   /* its width: the flex grow's */
        lv_obj_set_size(s_pass_sw, 44, 24);
    } else {
        muse_settings_ui_card_fit(c, s_list_w, 60 + s_icon_gap);
    }
#endif
    s_pass_lock = icon_row(list, MUSE_ICON_DISPLAY, "Lock", &s_pass_lock_val, on_nav, (void *)&PASS_LOCK);
#if CONFIG_MUSE_CHARM_UI
    set_charm_icon(s_pass_lock, MUSE_CHARM_ICON_LOCK);
#endif
    set_text(s_pass_lock_val, pass_lock_name(muse_passcode_lock_mode()));
    s_pass_change = icon_row(list, MUSE_ICON_TOUCH, fit_label("Change Passcode", "Change Code"), NULL, on_pass_change,
                             NULL);
    if (!stacked_rows()) {
        muse_settings_ui_card_fit(s_pass_change, s_list_w, 0);
    }
    group(lv_obj_get_parent(switch_row(list, "Keep Unlocked Near iPhone", muse_settings_keep_unlocked(), on_keep_unlocked_sw)));
    note(list, "Keep the Muse app open. After you unlock the charm, it stays unlocked for up to 4 hours. It locks 1 minute after your iPhone disconnects. Needs Bluetooth, which then stays on while asleep and uses more battery.");
#if CONFIG_MUSE_CHARM_UI
    lv_obj_t *start = icon_row(list, MUSE_ICON_LOCK, "Guest Mode", NULL, on_guest, NULL);
    set_charm_icon(start, MUSE_CHARM_ICON_PERSON);
    group(start);
    note(list, "Blocks Muse, resets and pairing. You can also hold Lock in Quick Settings.");
#endif
}

static void tick_pass(void)
{
    if (s_pass_lock_val) {
        set_text(s_pass_lock_val, pass_lock_name(muse_passcode_lock_mode()));
    }
}

static void tick_pass_lock(void)
{
    muse_pass_lock_t m = muse_passcode_lock_mode();
    for (int i = 0; i < 2; i++) {
        set_check(s_pass_lock_checks[i], (int)m == i);
    }
}

static void on_pass_lock_choice(lv_event_t *e)
{
    muse_passcode_set_lock_mode((muse_pass_lock_t)(intptr_t)lv_event_get_user_data(e));
    tick_pass_lock();
}

static void build_pass_lock_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_pass_lockp = page(tile, "Lock", true, &list);
    static const char *const NAMES[] = { "Screen Off", "After 5 Minutes" };
    for (int i = 0; i < 2; i++) {
        s_pass_lock_rows[i] = choice_row(list, NAMES[i], &s_pass_lock_checks[i], on_pass_lock_choice, (void *)(intptr_t)i);
    }
    tick_pass_lock();
}

/* ---------- About ---------- */

static lv_obj_t *s_about_fw, *s_about_id, *s_about_model, *s_about_note;
static const char *about_hint(void)
{
    return muse_settings_developer() ? "Developer mode is on." : "Tap Firmware five times for developer settings.";
}

static void on_about_fw(lv_event_t *e);

static void build_about_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_aboutp = page(tile, "About", true, &list);
    s_about_model = info_row(list, "Model");
    s_about_fw = info_row(list, "Firmware");
    lv_obj_add_flag(lv_obj_get_parent(s_about_fw), LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(lv_obj_get_parent(s_about_fw), on_about_fw, LV_EVENT_CLICKED, NULL);
    s_about_id = info_row(list, "ID");
    s_about_reset = info_row(list, "Last Reset");
    s_about_note = note(list, about_hint());
    s_fw_taps = 0;
}

static void tick_about(void)
{
    set_text(s_about_model, CHARM_OR("Amulet", muse_board->name));
    set_text(s_about_fw, esp_app_get_description()->version);
    muse_ble_status_t b;
    muse_ble_status(&b);
    set_text(s_about_id, b.name);
    set_text(s_about_reset, muse_settings_ui_last_reset());
    /* The tap counter goes back to the hint once the taps stop. */
    if (s_fw_taps && esp_timer_get_time() - s_fw_tap_us >= 3000000) {
        s_fw_taps = 0;
        set_text(s_about_note, about_hint());
    }
}

#if CONFIG_MUSE_CHARM_UI
/* A thin bar from 0 to 100, as Wear's LinearProgressIndicator. */
static lv_obj_t *progress_bar(lv_obj_t *list)
{
    lv_obj_t *bar = lv_bar_create(list);
    lv_obj_set_size(bar, lv_pct(90), muse_charm_px(4));
    lv_obj_set_style_bg_color(bar, lv_color_hex(MUSE_CHARM_SURFACE_HIGH), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(MUSE_CHARM_PRIMARY_DIM), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(bar, 100, 0);
    return bar;
}
#endif

#if CONFIG_MUSE_APPS_NAV
/* ---------- Activity Monitor (opened from the Apps menu) ---------- */

#define ACTIVITY_REFRESH_US 2000000

static EXT_RAM_BSS_ATTR struct {
    lv_obj_t *cpu[2], *cpu_bar[2], *ram, *ram_bar, *psram, *psram_bar, *storage, *storage_bar;
    lv_obj_t *temp, *wifi, *app, *uptime, *lowest, *largest;
    temperature_sensor_handle_t sensor;   /* on while the page is open; NULL if it couldn't start */
    int64_t shown_us, cpu_at_us, busy_us[2];
} s_act;

/* A name with its value at the end of the line, over a bar. */
static lv_obj_t *meter(lv_obj_t *list, const char *name, lv_obj_t **bar)
{
    lv_obj_t *line = lv_obj_create(list);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, lv_pct(90), LV_SIZE_CONTENT);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    label(line, s_font_label, COLOR_TEXT, name);
    lv_obj_t *value = label(line, s_font_value, COLOR_DIM, "-");
    *bar = progress_bar(list);
    lv_obj_set_style_margin_bottom(*bar, muse_charm_px(8), 0);
    return value;
}

static void build_activity(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_activity = page(tile, "Activity Monitor", true, &list);
    s_act.cpu[0] = meter(list, "CPU 1", &s_act.cpu_bar[0]);
    s_act.cpu[1] = meter(list, "CPU 2", &s_act.cpu_bar[1]);
    s_act.ram = meter(list, "RAM", &s_act.ram_bar);
    s_act.psram = meter(list, "PSRAM", &s_act.psram_bar);
    s_act.storage = meter(list, "Storage", &s_act.storage_bar);
    s_act.temp = info_row(list, "Temperature");
    s_act.wifi = info_row(list, "Wi-Fi");
    s_act.app = info_row(list, "Last App");
    s_act.uptime = info_row(list, "Uptime");
    s_act.lowest = info_row(list, "Lowest Free RAM");
    s_act.largest = info_row(list, "Largest Free Block");
    s_act.shown_us = s_act.cpu_at_us = 0;
    const temperature_sensor_config_t range = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&range, &s_act.sensor) != ESP_OK) {
        s_act.sensor = NULL;
    } else if (temperature_sensor_enable(s_act.sensor) != ESP_OK) {
        temperature_sensor_uninstall(s_act.sensor);
        s_act.sensor = NULL;
    }
}

static void activity_closed(void)
{
    if (s_act.sensor) {
        temperature_sensor_disable(s_act.sensor);
        temperature_sensor_uninstall(s_act.sensor);
        s_act.sensor = NULL;
    }
}

static void show_cpu(void)
{
    int64_t at_us, busy_us[2];
    if (!muse_battery_cpu_us(&at_us, busy_us) || at_us == s_act.cpu_at_us) {
        return;
    }
    int64_t span = at_us - s_act.cpu_at_us;
    for (int i = 0; s_act.cpu_at_us && i < 2; i++) {
        int pct = LV_CLAMP(0, (int)((busy_us[i] - s_act.busy_us[i]) * 100 / span), 100);
        char text[16];
        snprintf(text, sizeof(text), "%d%%", pct);
        set_text(s_act.cpu[i], text);
        lv_bar_set_value(s_act.cpu_bar[i], pct, LV_ANIM_ON);
    }
    s_act.cpu_at_us = at_us;
    memcpy(s_act.busy_us, busy_us, sizeof(busy_us));
}

/* How much of total is used, in text and as the bar. */
static void show_used(lv_obj_t *value, lv_obj_t *bar, size_t used, size_t total)
{
    const size_t mb = 1024 * 1024;
    unsigned kb = used / 1024, u = used / (mb / 10), t = total / (mb / 10);   /* u and t: tenths of a MB */
    char text[40];
    if (total < mb) {
        snprintf(text, sizeof(text), "%u / %u KB", kb, (unsigned)(total / 1024));
    } else if (!u) {
        snprintf(text, sizeof(text), "%u KB / %u.%u MB", kb, t / 10, t % 10);
    } else {
        snprintf(text, sizeof(text), "%u.%u / %u.%u MB", u / 10, u % 10, t / 10, t % 10);
    }
    set_text(value, text);
    lv_bar_set_value(bar, (int)(used / (total / 100)), LV_ANIM_ON);
}

static void show_heap(lv_obj_t *value, lv_obj_t *bar, uint32_t caps)
{
    size_t total = heap_caps_get_total_size(caps);
    show_used(value, bar, total - heap_caps_get_free_size(caps), total);
}

/* The chip's own, some degrees above the room's. */
static void show_temperature(void)
{
    float c;
    char text[24] = "-";
    if (s_act.sensor && temperature_sensor_get_celsius(s_act.sensor, &c) == ESP_OK) {
        snprintf(text, sizeof(text), "%s, %d°C", c < 65 ? "Normal" : c < 80 ? "Warm" : "Hot", (int)(c + 0.5f));
    }
    set_text(s_act.temp, text);
}

static void show_wifi(void)
{
    static const char *const SIGNAL[] = { "Weak", "Fair", "Good" };
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    char text[24];
    if (w.state == MUSE_WIFI_CONNECTED) {
        snprintf(text, sizeof(text), "%s, %d dBm", SIGNAL[muse_charm_wifi_level(w.rssi) - 1], w.rssi);
    }
    set_text(s_act.wifi, w.state == MUSE_WIFI_CONNECTED ? text : w.state == MUSE_WIFI_OFF ? "Off" : "Not connected");
}

static void tick_activity(void)
{
    int64_t now = esp_timer_get_time();
    if (s_act.shown_us && now - s_act.shown_us < ACTIVITY_REFRESH_US) {
        return;
    }
    s_act.shown_us = now;
    char text[80];
    show_cpu();
    show_heap(s_act.ram, s_act.ram_bar, MALLOC_CAP_INTERNAL);
    show_heap(s_act.psram, s_act.psram_bar, MALLOC_CAP_SPIRAM);
    size_t used, total;
    muse_app_view_storage(&used, &total);
    if (total) {
        show_used(s_act.storage, s_act.storage_bar, used, total);
    }
    show_temperature();
    show_wifi();
    snprintf(text, sizeof(text), "%u KB since restart",
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
    set_text(s_act.lowest, text);
    /* This one walks the heap with its lock held: fine for internal RAM, too long for PSRAM. */
    snprintf(text, sizeof(text), "%u KB", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    set_text(s_act.largest, text);
    size_t peak;
    const char *app = muse_app_view_last(&peak);
    if (app) {
        snprintf(text, sizeof(text), "%s, %u KB", app, (unsigned)(peak / 1024));
        muse_text_to_ascii(text, sizeof(text));
    }
    set_text(s_act.app, app ? text : "None since restart");
    set_text(s_act.uptime, time_span(now / 60000000, text));
}

static const page_t ACTIVITY = { &s_activity, build_activity, NULL };
#endif

/* ---------- Battery ---------- */

static void on_battery_reset(lv_event_t *e)
{
    (void)e;
    muse_battery_reset();
    s_batt_shown_us = 0;   /* show it now */
}

static void build_usage(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_usage = page(tile, "Usage Details", true, &list);
    s_batt_shown_us = 0;
#if CONFIG_MUSE_CHARM_UI
    s_batt_status = note(list, "");
    s_batt_level = info_row(list, "Battery");
#endif
    s_batt_drain = info_row(list, "Used");
    s_batt_full = info_row(list, "A Full Charge");
    s_batt_off = info_row(list, "Screen Off");
    s_batt_slept = info_row(list, "Chip Asleep");
    s_batt_wakes = info_row(list, "Wakes");
    s_batt_busy = info_row(list, "CPU Busy");
    s_batt_awake = note(list, "");
    button(list, LV_SYMBOL_REFRESH "  Start Over", COLOR_ACCENT, on_battery_reset, NULL);
    note(list, "Tracking starts when you unplug. Allow a few hours for a reliable estimate.");
}

static const page_t USAGE = { &s_usage, build_usage, CHARM_OR(&DEV, &BATTERY) };

#if CONFIG_MUSE_CHARM_UI
const char *muse_settings_ui_charge_status(const muse_power_t *p)
{
    return p->charge_done     ? muse_settings_battery_protect() ? "Charged to about 90%" : "Fully charged"
           : !p->charging     ? "Not charging"
           : p->charge_hot    ? "Charging slowly to stay cool"
           : p->charge_ending ? "Almost full"
                              : "Charging";
}

static void on_saver_sw(lv_event_t *e)
{
    muse_battery_set_saver(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void on_battery_percent_sw(lv_event_t *e)
{
    muse_settings_set_battery_percent(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void tick_charging(void)
{
    int ma = muse_board->charge_ma();
    for (int i = 0; i < CHARGE_COUNT; i++) {
        set_check(s_charge_checks[i], CHARGE_MA[i] == ma);
    }
}

static void on_protect_sw(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    muse_settings_set_battery_protect(on);
    muse_board->protect_battery(on);
}

static void on_charge_choice(lv_event_t *e)
{
    muse_board->set_charge_ma((int)(intptr_t)lv_event_get_user_data(e));
    tick_charging();
}

static void build_charging(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_charging = page(tile, "Charging", true, &list);
    switch_row(list, "Battery Protection", muse_settings_battery_protect(), on_protect_sw);
    note(list, "Stops at about 90% so the battery lasts longer.");
    section(list, "Maximum Current");
    for (int i = 0; i < CHARGE_COUNT; i++) {
        char text[8];
        snprintf(text, sizeof(text), "%d mA", CHARGE_MA[i]);
        choice_row(list, text, &s_charge_checks[i], on_charge_choice, (void *)(intptr_t)CHARGE_MA[i]);
    }
    note(list, "Choose no more than your battery's capacity: up to 400 mA for 400 mAh.");
}

static const page_t CHARGING = { &s_charging, build_charging, &BATTERY };
#endif

static void build_battery_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_battery = page(tile, "Battery", true, &list);
    s_batt_shown_us = 0;
#if CONFIG_MUSE_CHARM_UI
    muse_battery_ui_build(list);
    s_saver_sw = switch_row(list, "Battery Saver", muse_battery_saver(), on_saver_sw);
    group(lv_obj_get_parent(s_saver_sw));
    s_saver_note = note(list, "");
    s_charge_value = NULL;
    if (muse_board->set_charge_ma) {
        row(list, NULL, "Charging", &s_charge_value, on_nav, (void *)&CHARGING);
    }
    switch_row(list, "Battery Percentage", muse_settings_battery_percent(), on_battery_percent_sw);
#else
    s_batt_status = note(list, "");
    s_batt_level = info_row(list, "Battery");
    row(list, NULL, "Usage Details", NULL, on_nav, (void *)&USAGE);
#endif
}

/* A per-mille figure as a percentage. */
static void set_pm(lv_obj_t *l, int pm)
{
    char buf[16] = "-";
    if (pm >= 0) {
        snprintf(buf, sizeof(buf), "%d.%d%%", pm / 10, pm % 10);
    }
    set_text(l, buf);
}

static void tick_battery(void)
{
    int64_t now = esp_timer_get_time();
    if (s_batt_shown_us && now - s_batt_shown_us < (muse_board->epaper ? 30000000 : 1000000)) {
        return;
    }
    s_batt_shown_us = now;
    muse_power_t p = muse_state_power();
#if CONFIG_MUSE_CHARM_UI
    if (s_current == s_battery) {
        muse_battery_ui_update(&p, muse_settings_ui_charge_status(&p));
        lv_obj_set_state(s_saver_sw, LV_STATE_CHECKED, muse_battery_saver());
        lv_obj_t *button = lv_obj_get_parent(s_saver_sw);
        if (p.usb != lv_obj_has_state(button, LV_STATE_DISABLED)) {
            muse_charm_button_enable(button, !p.usb);
            lv_obj_set_style_opa(s_saver_sw, p.usb ? LV_OPA_40 : LV_OPA_COVER, 0);
        }
        set_text(s_saver_note, p.usb ? "Works on battery only." : "");
        if (s_charge_value) {
            set_val(s_charge_value, "Up to %d mA", muse_board->charge_ma());
        }
        return;
    }
#endif
    muse_battery_t b;
    muse_battery_read(&b);
    char buf[96], t[SPAN_CAP];

    time_span(b.secs / 60, t);
    if (!b.started) {
        strlcpy(buf, T(p.battery_pct < 0 ? "No battery" : "Unplug USB to start measuring."), sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), T(b.running ? "On battery for %s" : "Last run: %s on battery"), t);
    }
    set_text(s_batt_status, buf);

    if (p.battery_pct < 0) {
        strlcpy(buf, T("None"), sizeof(buf));
    } else if (p.battery_mv) {
        snprintf(buf, sizeof(buf), "%s%d%%  %d.%02d V", p.charging ? LV_SYMBOL_CHARGE " " : "", p.battery_pct,
                 p.battery_mv / 1000, p.battery_mv % 1000 / 10);
    } else {
        snprintf(buf, sizeof(buf), "%s%d%%", p.charging ? LV_SYMBOL_CHARGE " " : "", p.battery_pct);
    }
    set_text(s_batt_level, buf);
    lv_obj_set_flag(row_card(s_batt_level), LV_OBJ_FLAG_HIDDEN, p.battery_pct < 0);
    if (s_current != s_usage) return;

    int used = b.pct_start - b.pct_now, rate10, full_h;
    if (!b.started) {
        set_text(s_batt_drain, "-");
        set_text(s_batt_full, "-");
    } else if (muse_battery_drain(&b, &rate10, &full_h)) {
        snprintf(buf, sizeof(buf), "%d%%, %d.%d%%/h", used, rate10 / 10, rate10 % 10);
        set_text(s_batt_drain, buf);
        snprintf(buf, sizeof(buf), T("lasts ~%d h"), full_h);
        set_text(s_batt_full, buf);
    } else {
        snprintf(buf, sizeof(buf), T("%d%% so far"), used > 0 ? used : 0);
        set_text(s_batt_drain, buf);
        set_text(s_batt_full, CHARM_OR("Measuring...", "measuring"));
    }

    set_pm(s_batt_off, b.started ? b.screen_off_pm : -1);
    set_pm(s_batt_slept, b.started ? b.slept_pm : -1);
    set_pm(s_batt_busy, b.started ? b.busy_pm : -1);
    if (b.started && b.secs && b.slept_pm >= 0) {
        int per10 = (int)(b.sleeps * 10LL / b.secs);
        snprintf(buf, sizeof(buf), "%d.%d/s", per10 / 10, per10 % 10);
        set_text(s_batt_wakes, buf);
    } else {
        set_text(s_batt_wakes, "-");
    }
    buf[0] = '\0';
    if (b.started && b.awake[0]) {
        snprintf(buf, sizeof(buf), T("Also kept awake by: %s"), b.awake);
    }
    set_text(s_batt_awake, buf);
}

/* ---------- Power ---------- */

static void power_off(lv_event_t *e)
{
    (void)e;
    show(s_home);
    muse_ui_show_face();
    muse_input_request_power_off();
}

static void restart(lv_event_t *e)
{
    (void)e;
    show(s_home);
    muse_ui_show_face();
    muse_input_request_restart();
}

static void on_power_row(lv_event_t *e)
{
    (void)e;
#if CONFIG_MUSE_CHARM_OTA
    if (charm_busy()) return;
#endif
    if (muse_board->power_off_battery_only && !muse_state_on_battery_real()) {
        set_text(s_home_power, "Unplug first");
        return;
    }
    char detail[48] = "";
#if CONFIG_MUSE_CHARM_UI
    char at[12];
    if (muse_ui_next_alarm(at, sizeof(at))) snprintf(detail, sizeof(detail), "Your %s alarm won't ring.", at);
#endif
    confirm_action("Power Off?", *detail ? detail : NULL, "Power Off", power_off);
}

static void on_restart_row(lv_event_t *e)
{
    (void)e;
#if CONFIG_MUSE_CHARM_OTA
    if (charm_busy()) return;
#endif
    confirm_button("Restart?", NULL, "Restart", CHARM_OR(COLOR_ACCENT, COLOR_DANGER), restart);
}

/* ---------- Developer (only in developer mode) ---------- */

static lv_obj_t *s_dev_heap, *s_dev_up, *s_dev_sw, *s_dev_tests, *s_tests_vib;
/* Developer > Tests > Ask Muse for an image (muse_link_image_*): its button
 * and the line under it. */
static lv_obj_t *s_tests_img, *s_tests_img_lbl, *s_tests_img_note;
static void build_dev_page(lv_obj_t *tile);
static void build_tests_page(lv_obj_t *tile);
static const page_t DEV = { &s_dev, build_dev_page, NULL };
#if CONFIG_MUSE_CHARM_UI
static const uint8_t NAP_S[] = { 30, 60, 120 };
static const char *const NAP_NAMES[] = { "30 Seconds", "1 Minute", "2 Minutes" };
#define NAP_COUNT (int)(sizeof(NAP_S))
static lv_obj_t *s_nap_value, *s_nap_note, *s_nap_checks[NAP_COUNT];

static void tick_nap_page(void)
{
    for (int i = 0; i < NAP_COUNT; i++) {
        set_check(s_nap_checks[i], NAP_S[i] == muse_settings_nap_s());
    }
}

static void on_nap_choice(lv_event_t *e)
{
    muse_settings_set_nap_s((int)(intptr_t)lv_event_get_user_data(e));
    tick_nap_page();
}

static void build_nap_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_nap_page = page(tile, "Deep Sleep After", true, &list);
    for (int i = 0; i < NAP_COUNT; i++) {
        choice_row(list, NAP_NAMES[i], &s_nap_checks[i], on_nap_choice, (void *)(intptr_t)NAP_S[i]);
    }
    note(list, "The time from the screen turning off until Wi-Fi and Bluetooth do. Battery Saver takes 10 seconds.");
}

static const page_t NAP = { &s_nap_page, build_nap_page, &DEV };

static const int HISTORY_KB[] = { 0, 64, 256 };
static const char *const HISTORY_NAMES[] = { "Off", "64 KB", "256 KB" };
#define HISTORY_COUNT (int)(sizeof(HISTORY_KB) / sizeof(HISTORY_KB[0]))
static lv_obj_t *s_history_value, *s_history_checks[HISTORY_COUNT], *s_history_card, *s_history_note;

static void tick_history_page(void)
{
    for (int i = 0; i < HISTORY_COUNT; i++) set_check(s_history_checks[i], HISTORY_KB[i] == muse_settings_history_kb());
    lv_obj_set_hidden(s_history_card, !muse_settings_history_kb());
    static const char *const RESULTS[] = {
        [MUSE_HISTORY_NOT_SAVED] = "Goes to the microSD card now and then.",
        [MUSE_HISTORY_SAVING] = "Saving...",
        [MUSE_HISTORY_SAVED] = "Saved as amulet-history.txt. Whoever has the card can read it.",
        [MUSE_HISTORY_NOT_WRITTEN] = "Couldn't save. " MUSE_CARD_ADVICE,
    };
    set_text(s_history_note, muse_settings_history_card() ? RESULTS[muse_history_save_result()]
                                                          : "Keeps it after a restart, on a microSD card.");
    lv_obj_set_hidden(s_history_note, !muse_settings_history_kb());   /* set_text() shows it */
}

static void on_history_card(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    muse_settings_set_history_card(on);
    if (on) muse_history_save_now(0);
    tick_history_page();
}

static void tick_history(void)
{
    for (int i = 0; i < HISTORY_COUNT; i++) {
        if (HISTORY_KB[i] == muse_settings_history_kb()) set_text(s_history_value, HISTORY_NAMES[i]);
    }
}

static void on_history_choice(lv_event_t *e)
{
    muse_settings_set_history_kb((int)(intptr_t)lv_event_get_user_data(e));
    tick_history_page();
}

static void build_history_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_history_page = page(tile, "Usage History", true, &list);
    for (int i = 0; i < HISTORY_COUNT; i++) {
        choice_row(list, HISTORY_NAMES[i], &s_history_checks[i], on_history_choice, (void *)(intptr_t)HISTORY_KB[i]);
    }
    lv_obj_t *card = switch_row(list, "Save to microSD Card", muse_settings_history_card(), on_history_card);
    s_history_card = lv_obj_get_parent(card);
    group(s_history_card);
    s_history_note = note(list, "");
    note(list, "Screen, app, connection and battery times, for your computer to read. Muse never gets them. A restart or a new "
               "size starts the memory over.");
}

static const page_t HISTORY = { &s_history_page, build_history_page, &DEV };

static void on_fast_screen(lv_event_t *e)
{
    muse_settings_set_fast_screen(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void on_nap_now(lv_event_t *e)
{
    (void)e;
    muse_input_nap_now("Deep Sleep Now");
}

static void tick_nap(void)
{
    for (int i = 0; i < NAP_COUNT; i++) {
        if (NAP_S[i] == muse_settings_nap_s()) set_text(s_nap_value, NAP_NAMES[i]);
    }
    int left = muse_timing_test_left_s();
    lv_obj_set_hidden(s_nap_note, !left);
    if (left) {
        char text[64];
        snprintf(text, sizeof(text), "Test timings are on for %d more min.", (left + 59) / 60);
        set_text(s_nap_note, text);
    }
}
#endif
static const page_t TESTS = { &s_tests, build_tests_page, &DEV };

/* The board's vibration actuator, where the haptics engine runs one
 * (the page only on gadgets with one). */
static bool vib_caps(void *out)
{
#if MUSE_VIB_TESTS
    mght_caps_t c;
    bool ok = mg_ble_haptic_test_caps(&c);
    if (out) {
        *(mght_caps_t *)out = c;
    }
    return ok;
#else
    (void)out;
    return false;
#endif
}

/* Developer mode's row in Settings follows the setting (a console or a
 * factory reset may change it too). */
static void sync_dev_row(void)
{
    if (s_home_dev && lv_obj_has_flag(s_home_dev, LV_OBJ_FLAG_HIDDEN) == muse_settings_developer()) {
        lv_obj_set_flag(s_home_dev, LV_OBJ_FLAG_HIDDEN, !muse_settings_developer());
    }
}

static void on_dev_tone(lv_event_t *e)
{
    (void)e;
    muse_voice_request_chirp();
}

/* The switch at the top: off leaves for Settings, where the row is gone. */
static void on_dev_sw(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    muse_settings_set_developer(on);
    sync_dev_row();
    if (!on) {
        show(s_home);
    }
}

#if CONFIG_MUSE_CHARM_OTA
static void server_done(const char *address)
{
    if (charm_set_server(charm_server_enabled(), address)) {
        set_text(s_address, address);
        set_text(s_server_note, "Enter the base URL without the filename.");
    } else {
        set_text(s_server_note, charm_busy() ? "Update in progress." : "Enter an HTTP or HTTPS server address.");
    }
}

static void edit_server(lv_event_t *e)
{
    (void)e;
    open_text("Server Address", charm_server(), false, CHARM_SERVER_CAP - 1,
              "http://192.168.1.2:8080", server_done, s_dev);
}

static void custom_server(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (!charm_set_server(on, charm_server())) {
        lv_obj_set_state(s_custom_switch, LV_STATE_CHECKED, charm_server_enabled());
        set_text(s_server_note, charm_busy() ? "Update in progress." : "Couldn't save the server.");
    }
    lv_obj_set_hidden(s_address_row, !charm_server_enabled());
    lv_obj_set_hidden(s_server_note, !charm_server_enabled() && !on);
}
#endif

#if CONFIG_MUSE_CHARM_OTA
static lv_obj_t *s_wireless_note, *s_wireless_pin;

static void pair_computer(lv_event_t *e)
{
    (void)e;
    muse_wireless_pair();
}

static void forget_computer(lv_event_t *e)
{
    (void)e;
    go_back();
    muse_wireless_forget();
}

static void ask_forget_computer(lv_event_t *e)
{
    (void)e;
    confirm_action("Forget Computer?", "Pair again to control the charm over Wi-Fi.", "Forget", forget_computer);
}

static void wireless_note(void)
{
    char text[120], pin[8];
    muse_wireless_note(text, sizeof(text), pin);
    set_text(s_wireless_note, text);
    set_text(s_wireless_pin, pin);
    lv_obj_set_hidden(lv_obj_get_parent(s_wireless_pin), !pin[0]);
}
#endif

static void build_dev_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_dev = page(tile, "Developer", true, &list);
    s_dev_tests = NULL;
    s_dev_sw = switch_row(list, CHARM_OR("Developer", "Developer Mode"), muse_settings_developer(), on_dev_sw);
#if CONFIG_MUSE_CHARM_UI
    note(list, "Allows control over USB. Connect only to a computer you trust.");
#endif
#if CONFIG_MUSE_CHARM_OTA
    section(list, "Updates");
    s_custom_switch = switch_row(list, "Custom Update Server", charm_server_enabled(), custom_server);
    s_address_row = row(list, NULL, "Server Address", &s_address, edit_server, NULL);
    lv_obj_set_style_text_font(s_address, muse_charm_font(MUSE_CHARM_BODY), 0);
    set_text(s_address, charm_server());
    lv_obj_set_hidden(s_address_row, !charm_server_enabled());
    s_server_note = note(list, "Enter the base URL without the filename.");
    lv_obj_set_hidden(s_server_note, !charm_server_enabled());
    section(list, "Computer");
    button(list, "Wireless Debugging", COLOR_ACCENT, pair_computer, NULL);
    s_wireless_pin = info_row(list, "PIN");
    muse_charm_text(s_wireless_pin, MUSE_CHARM_TITLE);
    s_wireless_note = note(list, "");
    wireless_note();
    button(list, "Forget Computer", COLOR_DANGER, ask_forget_computer, NULL);
#endif
#if CONFIG_MUSE_CHARM_UI
    section(list, "Deep Sleep");
    row(list, NULL, "Deep Sleep After", &s_nap_value, on_nav, (void *)&NAP);
    button(list, LV_SYMBOL_EYE_CLOSE " Deep Sleep Now", COLOR_ACCENT, on_nap_now, NULL);
    s_nap_note = note(list, "");
    section(list, "Sound");
    s_speech_sl = slider(list, "Speech Gain", 0, MUSE_SPEECH_GAIN_MAX / 3, muse_settings_speech_gain() / 3, &s_speech_val, on_speech_gain);
    set_val(s_speech_val, "%d dB", muse_settings_speech_gain());
    section(list, "Diagnostics");
    lv_obj_t *since;
    row(list, NULL, "Usage Details", &since, on_nav, (void *)&USAGE);
    set_text(since, "Since you unplugged");
    row(list, NULL, "Usage History", &s_history_value, on_nav, (void *)&HISTORY);
    switch_row(list, "Fast Screen Updates", muse_settings_fast_screen(), on_fast_screen);
    note(list, "Sends to the screen at 80 MHz instead of 40. A change takes a restart.");
    tick_nap();
    tick_history();
#endif
    s_dev_heap = dev_row(list, "Free Memory");
    s_dev_up = dev_row(list, "Uptime");
    /* Tests: only when the gadget has one (Vibration with an actuator, Ask
     * Muse for an image with the device session's picture test). */
    bool vib = vib_caps(NULL), img = muse_link_image_test();
    if (vib || img) {
        lv_obj_t *v;
        s_dev_tests = row(list, NULL, "Tests", &v, on_nav, (void *)&TESTS);
        set_text(v, vib && img ? "2 tests" : vib ? "Vibration" : "Muse image");
    }
    if (muse_board->audio_init) {
        group(button(list, CHARM_OR(LV_SYMBOL_VOLUME_MAX " Test Tone", "Test Tone"), COLOR_ACCENT, on_dev_tone, NULL));
    }
    group(button(list, CHARM_OR(LV_SYMBOL_LOOP " Restart", "Restart"), CHARM_OR(COLOR_ACCENT, COLOR_DANGER), on_restart_row, NULL));
#if !CONFIG_MUSE_CHARM_UI
    note(list, "USB console enabled. Connect only to a trusted computer.");
#endif
}

static void tick_dev(void)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    set_text(s_dev_heap, buf);
    set_text(s_dev_up, time_span(esp_timer_get_time() / 60000000, buf));
#if CONFIG_MUSE_CHARM_UI
    tick_nap();
    tick_history();
#endif
#if CONFIG_MUSE_CHARM_OTA
    wireless_note();
#endif
}

/* ---------- Developer > Tests > Vibration ---------- */

#if MUSE_VIB_TESTS
static void build_vib_page(lv_obj_t *tile);
static const page_t VIB = { &s_vib, build_vib_page, &TESTS };

static const uint16_t VIB_PULSES[MGHT_PULSE_COUNT] = MGHT_PULSES;
static mght_caps_t s_vib_caps;
static int s_vib_step;   /* the strength step: a test's only, never saved ("a test never changes settings") */
static lv_obj_t *s_vib_status, *s_vib_budget, *s_vib_str_val, *s_vib_minus, *s_vib_plus, *s_vib_stop;
static lv_obj_t *s_vib_pulse[MGHT_PULSE_COUNT], *s_vib_preset[MGHT_PRESET_LAST + 1], *s_vib_ring_val;

static uint8_t vib_strength(void)
{
    return (s_vib_caps.flags & MGHT_FLAG_STRENGTH) ? mght_strength_pct(&s_vib_caps, s_vib_step) : 0;
}

static void tick_vib(void);

static void vib_run(const mght_cmd_t *c)
{
    mg_ble_haptic_test(c);   /* the result shows in the status line */
    tick_vib();
}

static void on_vib_pulse(lv_event_t *e)
{
    mght_cmd_t c = { .op = MGHT_OP_PULSE, .strength = vib_strength() };
    c.ms = VIB_PULSES[(intptr_t)lv_event_get_user_data(e)];
    vib_run(&c);
}

static void on_vib_preset(lv_event_t *e)
{
    mght_cmd_t c = { .op = MGHT_OP_PRESET, .strength = vib_strength() };
    c.preset = (uint8_t)(intptr_t)lv_event_get_user_data(e);   /* Ring again stops it (mght_run) */
    vib_run(&c);
}

static void on_vib_stop(lv_event_t *e)
{
    (void)e;
    mght_cmd_t c = { .op = MGHT_OP_STOP };
    vib_run(&c);
}

static void show_strength(void)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%u%%", (unsigned)vib_strength());
    set_text(s_vib_str_val, buf);
}

static void on_vib_strength(lv_event_t *e)
{
    int step = s_vib_step + (int)(intptr_t)lv_event_get_user_data(e);
    s_vib_step = step < 1 ? 1 : step > s_vib_caps.strength_steps ? s_vib_caps.strength_steps : step;
    show_strength();
}

static void vib_leave(void)
{
    mght_status_t st;
    mg_ble_haptic_test_status(&st);
    if (st.playing) {
        mght_cmd_t c = { .op = MGHT_OP_STOP };
        mg_ble_haptic_test(&c);
    }
}

/* A small square button for the strength card's - and +. */
static lv_obj_t *step_button(lv_obj_t *parent, const char *sym, intptr_t d)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, s_row_h - 12, s_row_h - 12);
    lv_obj_set_style_radius(b, s_radius / 2 + 2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3a3358), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_CARD_PRESSED), LV_STATE_PRESSED);
    lv_obj_t *l = label(b, s_font_label, COLOR_TEXT, sym);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, on_vib_strength, LV_EVENT_CLICKED, (void *)d);
    return b;
}

static void build_vib_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    char buf[48];
    s_vib = page(tile, "Vibration", true, &list);
    vib_caps(&s_vib_caps);

    /* The status line, pinned under the title so a tap anywhere down the
     * list shows its result: the last result or refusal, the minute's on
     * time against its 20 s budget, patterns this boot. The list starts
     * below it. */
    lv_obj_t *band = lv_obj_create(s_vib);
    lv_obj_remove_style_all(band);
    lv_obj_set_size(band, lv_obj_get_style_width(list, 0), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(band, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(band, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(band, LV_OBJ_FLAG_SCROLLABLE);
    int32_t list_top = lv_obj_get_style_y(list, 0);
    lv_obj_align(band, LV_ALIGN_TOP_MID, 0, list_top);
    s_vib_status = label(band, s_font_value, COLOR_TEXT, "Ready");
    s_vib_budget = label(band, &lv_font_montserrat_16, COLOR_DIM, "");
    lv_obj_t *const lines[] = { s_vib_status, s_vib_budget };
    for (int i = 0; i < 2; i++) {
        lv_obj_set_width(lines[i], lv_pct(100));
        lv_label_set_long_mode(lines[i], LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(lines[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    /* Room for two lines of each (a result and the budget may wrap). */
    int32_t band_h = 2 * lv_font_get_line_height(s_font_value) + 2 * lv_font_get_line_height(&lv_font_montserrat_16);
    lv_obj_set_height(band, band_h);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, list_top + band_h + s_gap);
    lv_obj_set_height(list, muse_board->height - (list_top + band_h + s_gap));
    s_vib_step = mght_strength_step(&s_vib_caps, s_vib_caps.default_strength ? s_vib_caps.default_strength : 100);

    /* Header (read-only): the actuator and its shortest felt pulse. */
    lv_obj_t *h = card(list, false);
    lv_obj_set_height(h, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_ver(h, s_pad / 2 + 4, 0);
    lv_obj_set_style_pad_row(h, 2, 0);
    mght_actuator_text(&s_vib_caps, buf, sizeof(buf));
    label(h, s_font_label, COLOR_TEXT, buf);
    snprintf(buf, sizeof(buf), "Shortest pulse %u ms", (unsigned)s_vib_caps.min_on_ms);
    label(h, s_font_value, COLOR_DIM, buf);

    section(list, "Pulses");
    for (int i = 0; i < MGHT_PULSE_COUNT; i++) {
        lv_obj_t *v;
        snprintf(buf, sizeof(buf), "%u ms", (unsigned)VIB_PULSES[i]);
        s_vib_pulse[i] = row(list, NULL, buf, &v, on_vib_pulse, (void *)(intptr_t)i);
        if (VIB_PULSES[i] < s_vib_caps.min_on_ms) {
            /* Shorter than the actuator renders: drawn dim, played lengthened. */
            lv_obj_set_style_text_color(row_label(s_vib_pulse[i]), lv_color_hex(COLOR_DIM), 0);
            lv_obj_set_style_max_width(v, s_list_w * 2 / 3, 0);
            snprintf(buf, sizeof(buf), "lengthened to %u ms", (unsigned)mght_pulse_played_ms(&s_vib_caps, VIB_PULSES[i]));
            set_text(v, buf);
        }
    }

    section(list, "Presets");
    for (int p = MGHT_PRESET_FIRST; p <= MGHT_PRESET_LAST; p++) {
        lv_obj_t *v;
        s_vib_preset[p] = row(list, NULL, mght_preset_name((uint8_t)p, true), &v, on_vib_preset, (void *)(intptr_t)p);
        uint32_t ms = mght_preset_ms(&s_vib_caps, (uint8_t)p);
        if (p == MGHT_PRESET_RING) {
            s_vib_ring_val = v;
            snprintf(buf, sizeof(buf), "up to %u s", (unsigned)(ms / 1000));
        } else {
            snprintf(buf, sizeof(buf), "%u ms", (unsigned)ms);
        }
        set_text(v, buf);
    }

    s_vib_str_val = s_vib_minus = s_vib_plus = NULL;
    if (s_vib_caps.flags & MGHT_FLAG_STRENGTH) {
        note(list, "Strength (this test's only; never saved)");
        lv_obj_t *c = card(list, false);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        s_vib_minus = step_button(c, LV_SYMBOL_MINUS, -1);
        s_vib_str_val = label(c, s_font_label, COLOR_ACCENT, "");
        s_vib_plus = step_button(c, LV_SYMBOL_PLUS, 1);
        show_strength();
    }

    lv_obj_t *stop_lbl;
    s_vib_stop = button(list, "Stop", COLOR_DANGER, on_vib_stop, &stop_lbl);
    note(list, "Any key stops it too. Tests skip the Vibration switch, never the safety limits.");
}

static void tick_vib(void)
{
    if (!s_vib) {
        return;
    }
    mght_status_t st;
    mg_ble_haptic_test_status(&st);
    set_text(s_vib_status, st.line);
    char two[2 * MGHT_LINE_MAX];
    snprintf(two, sizeof(two), "%s\n%s", st.budget, st.boot);
    set_text(s_vib_budget, two);
    bool ringing = st.playing && st.preset == MGHT_PRESET_RING;
    lv_obj_t *ring = s_vib_preset[MGHT_PRESET_RING];
    /* Ringing: the card lit and outlined until the second tap, a key, Stop or 10 s. */
    if ((lv_obj_get_style_border_width(ring, 0) > 0) != ringing) {
        lv_obj_set_style_bg_color(ring, lv_color_hex(ringing ? COLOR_CARD_PRESSED : COLOR_CARD), 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(COLOR_ACCENT), 0);
        lv_obj_set_style_border_width(ring, ringing ? 2 : 0, 0);
    }
    char buf[24];
    snprintf(buf, sizeof(buf), "up to %u s", (unsigned)(mght_preset_ms(&s_vib_caps, MGHT_PRESET_RING) / 1000));
    set_text(s_vib_ring_val, ringing ? "tap to stop" : buf);
}
#else
static void vib_leave(void)
{
}
#endif

/* A page is going: its named controls with it (named(), the bench). */
static void forget_controls(lv_obj_t *p)
{
    if (p == s_aboutp) {
        s_about_fw = s_about_note = NULL;
        s_fw_taps = 0;
    } else if (p == s_dev) {
        s_dev_sw = s_dev_tests = NULL;
    } else if (p == s_passp) {
        s_pass_on = s_pass_sw = s_pass_change = s_pass_lock = s_pass_lock_val = NULL;
    } else if (p == s_pass_lockp) {
        memset(s_pass_lock_rows, 0, sizeof(s_pass_lock_rows));
        memset(s_pass_lock_checks, 0, sizeof(s_pass_lock_checks));
    } else if (p == s_facep) {
        memset(s_face_rows, 0, sizeof(s_face_rows));
        memset(s_face_checks, 0, sizeof(s_face_checks));
        s_face_avatar_lbl = s_face_size = s_face_size_val = NULL;
    } else if (p == s_ble) {
        s_link_reset_lbl = NULL;
    } else if (p == s_rotation) {
        memset(s_rot_checks, 0, sizeof(s_rot_checks));
        s_rot_popup = s_rot_btn_lbl = NULL;
#if CONFIG_MUSE_AUTO_ROTATE
        s_rot_auto_check = NULL;
#endif
    } else if (p == s_tests) {
        s_tests_vib = s_tests_img = s_tests_img_lbl = s_tests_img_note = NULL;
#if MUSE_VIB_TESTS
    } else if (p == s_vib) {
        s_vib_status = s_vib_budget = s_vib_str_val = s_vib_minus = s_vib_plus = s_vib_stop = s_vib_ring_val = NULL;
        memset(s_vib_pulse, 0, sizeof(s_vib_pulse));
        memset(s_vib_preset, 0, sizeof(s_vib_preset));
#endif
    }
}

#if CONFIG_MUSE_BOARD_WXM_WG1200
/* ---------- Weather (WG1200 BMP390 + SX1262 LoRa) ---------- */

static lv_obj_t *s_wx_indoor_temp, *s_wx_indoor_press, *s_wx_radio_region, *s_wx_radio_stats;
static lv_obj_t *s_wx_out_model, *s_wx_out_temp, *s_wx_out_wind, *s_wx_out_gust;
static lv_obj_t *s_wx_out_rain_rate, *s_wx_out_rain_daily, *s_wx_out_solar, *s_wx_out_age;

static void tick_weather(void);

static void on_weather_region_cycle(lv_event_t *e)
{
    (void)e;
    wg1200_weather_state_t st;
    wg1200_weather_get_state(&st);
    wg1200_weather_region_t next = (wg1200_weather_region_t)((st.region + 1) % WG1200_REGION_COUNT);
    wg1200_weather_set_region(next);
    wg1200_buzzer_beep(30);
    tick_weather();
}

static void format_wg1200_telemetry(char *buf, size_t cap)
{
    wg1200_weather_state_t st;
    wg1200_weather_get_state(&st);
    int n = 0;
    if (st.outdoor_valid) {
        n += snprintf(buf + n, cap - (size_t)n,
                      "%.1fC, %.0f%% RH, ",
                      (double)st.outdoor_temp_c, (double)st.outdoor_humidity_pct);
        if (st.bmp390_valid && (size_t)n < cap) {
            n += snprintf(buf + n, cap - (size_t)n,
                          "%.0fhPa, ",
                          (double)st.indoor_pressure_hpa);
        }
        if ((size_t)n < cap) {
            snprintf(buf + n, cap - (size_t)n,
                     "Wind %.1f/%.1fm/s %udeg, Rain %.1fmm/h (%.1fmm), UV %.1f.",
                     (double)st.wind_speed_ms, (double)st.wind_gust_ms, (unsigned)st.wind_dir_deg,
                     (double)st.rain_rate_mm_h, (double)st.rain_daily_mm,
                     (double)st.uv_index);
        }
    } else if (st.bmp390_valid) {
        snprintf(buf, cap, "%.1fhPa (waiting for outdoor station).",
                 (double)st.indoor_pressure_hpa);
    } else {
        snprintf(buf, cap, "Sensors initializing.");
    }
}

/* Sends `prompt` (malloc'd; the turn frees it) from the Muse face. */
static void send_wg1200_text(char *prompt)
{
    wg1200_buzzer_beep(30);
    show(s_home);
    muse_ui_show_face();
    muse_chat_ui_text_turn(prompt);
}

static void send_wg1200_prompt(const char *instruction)
{
    char telemetry[256];
    format_wg1200_telemetry(telemetry, sizeof(telemetry));
    size_t len = strlen(telemetry) + strlen(instruction) + 24;
    char *prompt = malloc(len);
    if (!prompt) {
        return;
    }
    snprintf(prompt, len, "Weather: %s %s", telemetry, instruction);
    send_wg1200_text(prompt);
}

static void on_wx_ask_brief(lv_event_t *e)
{
    (void)e;
    send_wg1200_prompt(
        "Give a 2-sentence microclimate & forecast brief in chat (no wg1200.notify).");
}

static void on_wx_ask_skycam(lv_event_t *e)
{
    (void)e;
    send_wg1200_prompt(
        "Fetch a fresh snapshot from my approved LAN sky camera over the Home Link tunnel "
        "(use device.discover if needed; if approval is waiting in the Muse app, tell me), "
        "cross-check the sky with these readings, and draw a 480x480 baseline JPEG via display.draw_file.");
}

static void on_wx_ask_smarthome(lv_event_t *e)
{
    (void)e;
    send_wg1200_prompt(
        "Run device.discover to scan the LAN, then advise on found smart-home devices for this weather.");
}

void muse_settings_ui_trigger_wg1200_weather_card(void)
{
    static const char *const k_styles[] = {
        "Retro 70s CRT TV",
        "Japanese Ukiyo-e Woodblock",
        "Studio Ghibli Anime",
        "NASA Mission Control HUD",
        "16-bit Pixel Art RPG",
        "Swiss Bauhaus Poster",
        "Watercolor Field Journal",
        "Cyberpunk Neon",
        "Vintage Nautical Chart",
        "Isometric 3D Diorama",
        "1920s Art Deco Poster",
        "Synthwave Sunset",
    };
    uint32_t r = esp_random();
    const char *style = k_styles[r % (sizeof(k_styles) / sizeof(k_styles[0]))];

    /* Where: the outdoor station's last GPS fix, else the build's fallback. */
    wg1200_weather_state_t st;
    wg1200_weather_get_state(&st);
    char location[80];
    if (st.gps_valid) {
        snprintf(location, sizeof(location), "%.4f%c, %.4f%c (station GPS)",
                 fabs(st.gps_lat), st.gps_lat < 0 ? 'S' : 'N',
                 fabs(st.gps_lon), st.gps_lon < 0 ? 'W' : 'E');
    } else {
        snprintf(location, sizeof(location), "%s (no GPS fix)",
                 CONFIG_MUSE_WG1200_FORECAST_LOCATION[0] ? CONFIG_MUSE_WG1200_FORECAST_LOCATION
                                                         : "unknown");
    }

    char telemetry[256];
    format_wg1200_telemetry(telemetry, sizeof(telemetry));

    /* The template set over the USB console (card.prompt=…), else the built-in
     * one: the live readings pick which forecast to trust, and what the user
     * has told Muse overrides every default but the delivery. */
    char *tpl = malloc(WG1200_CARD_PROMPT_MAX + 1);
    if (!tpl) {
        return;
    }
    wg1200_card_prompt_get(tpl, WG1200_CARD_PROMPT_MAX + 1);
    /* A 1023-char template with each placeholder several times; past that,
     * expansion truncates. */
    const size_t cap = 4096;
    char *prompt = malloc(cap);
    if (prompt) {
        size_t len = wg1200_card_prompt_expand(tpl, telemetry, location, style, prompt, cap);
        ESP_LOGI("wg1200_card", "weather card: \"%s\" style, %u-char prompt", style, (unsigned)len);
        send_wg1200_text(prompt);
    }
    free(tpl);
}

static void on_wx_ask_drawcard(lv_event_t *e)
{
    (void)e;
    muse_settings_ui_trigger_wg1200_weather_card();
}

static void build_weather_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_weather = page(tile, "Weather", true, &list);
    note(list, "Ask Muse (Swipe down on Muse face for Weather Card)");
    button(list, "Hyperlocal Brief", COLOR_ACCENT, on_wx_ask_brief, NULL);
    button(list, "Draw Weather Card", COLOR_ACCENT, on_wx_ask_drawcard, NULL);
    button(list, "Sky Camera Check", COLOR_ACCENT, on_wx_ask_skycam, NULL);
    button(list, "LAN Smart Home Check", COLOR_ACCENT, on_wx_ask_smarthome, NULL);
    note(list, "BMP390 Barometer + Outdoor SX1262 LoRa");
    s_wx_indoor_temp = info_row(list, "Gateway Temp");
    s_wx_indoor_press = info_row(list, "Barometric Pressure");
    row(list, LV_SYMBOL_WIFI, "LoRa Region", &s_wx_radio_region, on_weather_region_cycle, NULL);
    s_wx_radio_stats = info_row(list, "SX1262 RX");
    s_wx_out_model = info_row(list, "Outdoor Station");
    s_wx_out_temp = info_row(list, "Outdoor Temp/RH");
    s_wx_out_wind = info_row(list, "Wind Speed");
    s_wx_out_gust = info_row(list, "Wind Gust");
    s_wx_out_rain_rate = info_row(list, "Rain Rate");
    s_wx_out_rain_daily = info_row(list, "Daily Rain");
    s_wx_out_solar = info_row(list, "Solar / UV");
    s_wx_out_age = info_row(list, "Last Packet");
    note(list, "Tap LoRa Region to cycle EU868 / US915 / AS923. Receives WS1001 and WS1300 stations.");
}

static void tick_weather(void)
{
    wg1200_weather_state_t st;
    wg1200_weather_get_state(&st);
    char buf[64];

    if (st.bmp390_valid && !isnan(st.indoor_temp_c)) {
        snprintf(buf, sizeof(buf), "%.1f C", (double)st.indoor_temp_c);
        set_text(s_wx_indoor_temp, buf);
        snprintf(buf, sizeof(buf), "%.1f hPa", (double)st.indoor_pressure_hpa);
        set_text(s_wx_indoor_press, buf);
    } else {
        set_text(s_wx_indoor_temp, st.bmp390_detected ? "Reading..." : "Offline");
        set_text(s_wx_indoor_press, "-");
    }

    snprintf(buf, sizeof(buf), "%s (%.3f MHz)",
             wg1200_weather_region_name(st.region), (double)st.freq_hz / 1e6);
    set_text(s_wx_radio_region, buf);

    if (!st.sx1262_detected) {
        set_text(s_wx_radio_stats, "Offline");
    } else if (st.rx_packets_valid > 0) {
        snprintf(buf, sizeof(buf), "%lu pkts (%d dBm)",
                 (unsigned long)st.rx_packets_valid, (int)st.rssi_dbm);
        set_text(s_wx_radio_stats, buf);
    } else {
        set_text(s_wx_radio_stats, "Listening (0 pkts)");
    }

    if (st.outdoor_valid) {
        snprintf(buf, sizeof(buf), "%s #%lX%s",
                 st.station_model[0] ? st.station_model : "WXM",
                 (unsigned long)st.station_id,
                 st.battery_low ? " (LOW BAT)" : "");
        set_text(s_wx_out_model, buf);

        snprintf(buf, sizeof(buf), "%.1f C  /  %.0f%%",
                 (double)st.outdoor_temp_c, (double)st.outdoor_humidity_pct);
        set_text(s_wx_out_temp, buf);

        snprintf(buf, sizeof(buf), "%.1f m/s @ %u deg",
                 (double)st.wind_speed_ms, (unsigned)st.wind_dir_deg);
        set_text(s_wx_out_wind, buf);

        snprintf(buf, sizeof(buf), "%.1f m/s", (double)st.wind_gust_ms);
        set_text(s_wx_out_gust, buf);

        snprintf(buf, sizeof(buf), "%.1f mm/h", (double)st.rain_rate_mm_h);
        set_text(s_wx_out_rain_rate, buf);

        snprintf(buf, sizeof(buf), "%.1f mm", (double)st.rain_daily_mm);
        set_text(s_wx_out_rain_daily, buf);

        snprintf(buf, sizeof(buf), "%.0f W/m2  UV %.1f",
                 (double)st.solar_rad_wm2, (double)st.uv_index);
        set_text(s_wx_out_solar, buf);

        int64_t age_s = (esp_timer_get_time() - st.outdoor_updated_us) / 1000000LL;
        snprintf(buf, sizeof(buf), "%llds ago", (long long)age_s);
        set_text(s_wx_out_age, buf);
    } else {
        set_text(s_wx_out_model, "Waiting for signal...");
        set_text(s_wx_out_temp, "-");
        set_text(s_wx_out_wind, "-");
        set_text(s_wx_out_gust, "-");
        set_text(s_wx_out_rain_rate, "-");
        set_text(s_wx_out_rain_daily, "-");
        set_text(s_wx_out_solar, "-");
        set_text(s_wx_out_age, "-");
    }
}

/* ---------- WeatherXM Dual-Boot ---------- */

static lv_obj_t *s_wxm_slots_col, *s_wxm_confirm_col;
static lv_obj_t *s_wxm_running, *s_wxm_factory, *s_wxm_ota0;
static lv_obj_t *s_wxm_confirm_note, *s_wxm_confirm_btn_lbl;
static int s_wxm_selected_slot;   /* 0 = none, 1 = factory, 2 = ota_0 */

static lv_obj_t *slot_card(lv_obj_t *list, const char *slot_name, lv_obj_t **desc_out,
                           lv_event_cb_t cb, void *user)
{
    lv_obj_t *c = card(list, true);
    lv_obj_set_layout(c, LV_LAYOUT_NONE);
    lv_obj_set_height(c, 68);
    const int text_w = s_list_w - 32;

    char title[48];
    snprintf(title, sizeof(title), LV_SYMBOL_POWER "  Boot %s", slot_name);
    lv_obj_t *t = label(c, &lv_font_montserrat_20, COLOR_TEXT, title);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 10);

    lv_obj_t *arrow = label(c, &lv_font_montserrat_16, COLOR_ACCENT, LV_SYMBOL_RIGHT);
    lv_obj_align(arrow, LV_ALIGN_TOP_RIGHT, 0, 12);

    lv_obj_t *d = label(c, &lv_font_montserrat_16, COLOR_DIM, "");
    single_line(d, text_w);
    lv_obj_align(d, LV_ALIGN_BOTTOM_LEFT, 0, -10);
    if (desc_out) {
        *desc_out = d;
    }
    if (cb) {
        lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, user);
    }
    return c;
}

static void on_select_boot_slot(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    wxm_boot_info_t info;
    wxm_boot_get_info(&info);

    const esp_partition_t *part = (slot == 1) ? info.factory_part : info.ota0_part;
    const char *proj = (slot == 1) ? info.factory_project : info.ota0_project;
    const char *ver = (slot == 1) ? info.factory_version : info.ota0_version;
    if (!part) {
        return;
    }

    s_wxm_selected_slot = slot;
    wg1200_buzzer_beep(30);

    char prompt[128];
    snprintf(prompt, sizeof(prompt), "Reboot into %s (%s %s)?",
             part->label, proj, ver);
    set_text(s_wxm_confirm_note, prompt);
    set_text(s_wxm_confirm_btn_lbl, LV_SYMBOL_POWER "  Confirm Reboot");

    lv_obj_add_flag(s_wxm_slots_col, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_wxm_confirm_col, LV_OBJ_FLAG_HIDDEN);
}

static void on_confirm_boot_slot(lv_event_t *e)
{
    (void)e;
    wxm_boot_info_t info;
    wxm_boot_get_info(&info);
    const esp_partition_t *target = (s_wxm_selected_slot == 1) ? info.factory_part :
                                    (s_wxm_selected_slot == 2) ? info.ota0_part : NULL;
    if (!target) {
        return;
    }
    set_text(s_wxm_confirm_btn_lbl, "Rebooting...");
    wg1200_buzzer_beep(120);
    wxm_boot_to_partition(target);
}

static void on_cancel_boot_slot(lv_event_t *e)
{
    (void)e;
    s_wxm_selected_slot = 0;
    wg1200_buzzer_beep(20);
    lv_obj_add_flag(s_wxm_confirm_col, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_wxm_slots_col, LV_OBJ_FLAG_HIDDEN);
}

static void build_weatherxm_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_weatherxm = page(tile, "WeatherXM", true, &list);
    s_wxm_selected_slot = 0;

    s_wxm_slots_col = column(list);
    note(s_wxm_slots_col, "Tap any firmware slot below to boot from it.");
    s_wxm_running = info_row(s_wxm_slots_col, "Active (ota_1)");
    slot_card(s_wxm_slots_col, "factory", &s_wxm_factory, on_select_boot_slot, (void *)(intptr_t)1);
    slot_card(s_wxm_slots_col, "ota_0", &s_wxm_ota0, on_select_boot_slot, (void *)(intptr_t)2);
    note(s_wxm_slots_col, "WeatherXM keys, NVS & SPIFFS are untouched. Hold top button 10s anytime for WeatherXM.");

    s_wxm_confirm_col = column(list);
    lv_obj_add_flag(s_wxm_confirm_col, LV_OBJ_FLAG_HIDDEN);
    s_wxm_confirm_note = note(s_wxm_confirm_col, "");
    button(s_wxm_confirm_col, LV_SYMBOL_POWER "  Confirm Reboot", COLOR_OK,
           on_confirm_boot_slot, &s_wxm_confirm_btn_lbl);
    button(s_wxm_confirm_col, "Cancel", COLOR_TEXT, on_cancel_boot_slot, NULL);
}

static void tick_weatherxm(void)
{
    wxm_boot_info_t info;
    wxm_boot_get_info(&info);
    char buf[96];
    set_text(s_wxm_running, "muse-gadget");

    if (info.factory_part) {
        snprintf(buf, sizeof(buf), "%s  %s", info.factory_project, info.factory_version);
        set_text(s_wxm_factory, buf);
    } else {
        set_text(s_wxm_factory, "Empty");
    }

    if (info.ota0_part) {
        snprintf(buf, sizeof(buf), "%s  %s", info.ota0_project, info.ota0_version);
        set_text(s_wxm_ota0, buf);
    } else {
        set_text(s_wxm_ota0, "Empty");
    }
}
#endif

/* ---------- Home ---------- */
/* ---------- Developer > Tests ---------- */

/* Ask Muse for an image: the request goes from the gadget's own session;
 * the line under the button follows the run (tick_tests). */
static void on_tests_img(lv_event_t *e)
{
    (void)e;
    char why[96];
    if (!muse_link_image_ask(why, sizeof(why)) && s_tests_img_note) {
        char line[128];
        snprintf(line, sizeof(line), "Can't ask: %s.", why);
        set_text(s_tests_img_note, line);
    }
}

#if CONFIG_MUSE_UI_THEME
static const char *appearance_name(void) {
    static const char *const names[]={"Automatic","Dark","Light"};
    return names[muse_theme_mode()];
}
static void on_appearance(lv_event_t *e) {
    (void)e;muse_theme_request_mode((muse_theme_mode_t)((muse_theme_mode()+1)%3));
}
static void tick_appearance(void) {
    set_text(s_appearance_mode,appearance_name());
    set_text(s_appearance_status,muse_theme_save_error()?"Could not save appearance":"");
}
static void build_appearance(lv_obj_t *tile) {
    lv_obj_t *list;s_appearance=page(tile,"APPEARANCE",true,&list);
    row(list,NULL,"Theme",&s_appearance_mode,on_appearance,NULL);
    note(list,"Automatic follows the content background when available.");
    s_appearance_status=note(list,"");tick_appearance();
}
static const page_t APPEARANCE={&s_appearance,build_appearance,NULL};
#endif
#if CONFIG_MUSE_AVATAR_SYNC
static void on_avatar_source(lv_event_t *e) {
    (void)e;
    muse_avatar_select(muse_avatar_source() == MUSE_AVATAR_PERSONAL ? MUSE_AVATAR_BUILTIN : MUSE_AVATAR_PERSONAL);
}
static void on_avatar_refresh(lv_event_t *e) { (void)e; muse_avatar_refresh(); }
static void on_avatar_clear(lv_event_t *e) { (void)e; muse_avatar_clear(); }
static void tick_avatar(void) {
    set_text(s_avatar_source, muse_avatar_source() == MUSE_AVATAR_PERSONAL ? "My Muse" : "Built-in");
    set_text(s_avatar_status, muse_avatar_status());
    if (muse_avatar_source() == MUSE_AVATAR_PERSONAL) lv_obj_remove_state(s_avatar_refresh, LV_STATE_DISABLED);
    else lv_obj_add_state(s_avatar_refresh, LV_STATE_DISABLED);
}
static void build_avatar_page(lv_obj_t *tile) {
    lv_obj_t *list;
    s_avatar = page(tile, "AVATAR", true, &list);
    row(list, NULL, "Source", &s_avatar_source, on_avatar_source, NULL);
    s_avatar_status = info_row(list, "Status");
    s_avatar_refresh = row(list, LV_SYMBOL_REFRESH, "Refresh Now", NULL, on_avatar_refresh, NULL);
    row(list, LV_SYMBOL_TRASH, "Clear Saved Avatar", NULL, on_avatar_clear, NULL);
    tick_avatar();
}
static const page_t AVATAR = { &s_avatar, build_avatar_page, NULL };
#endif

static void tick_tests(void)
{
    if (!s_tests_img_note) {
        return;
    }
    char line[128] = "";
    bool running = muse_link_image_status(line, sizeof(line));
    if (line[0]) {
        set_text(s_tests_img_note, line);
    }
    if (running) {
        /* A run under way (Muse making the picture, then showing it): the
         * page stays open past the menu's 30 s idle close, so its
         * line, and the result after, are there to read. */
        lv_display_trigger_activity(NULL);
    }
}

static void build_tests_page(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_tests = page(tile, "Tests", true, &list);
    s_tests_vib = s_tests_img = s_tests_img_lbl = s_tests_img_note = NULL;
    bool any = false;
    if (muse_link_image_test()) {
        s_tests_img = button(list, "Ask Muse for an Image", COLOR_ACCENT, on_tests_img, &s_tests_img_lbl);
        s_tests_img_note = note(list, "");
        tick_tests();
        any = true;
    }
#if MUSE_VIB_TESTS
    mght_caps_t c;
    if (vib_caps(&c)) {
        lv_obj_t *v;
        char buf[24];
        s_tests_vib = row(list, NULL, "Vibration", &v, on_nav, (void *)&VIB);
        mght_actuator_text(&c, buf, sizeof(buf));
        set_text(v, buf);
        note(list, "Test pulses and presets through the haptics engine, with its safety limits.");
        any = true;
    }
#endif
    if (!any) {
        note(list, "No tests on this board.");
    }
}

static void on_about_fw(lv_event_t *e)
{
    (void)e;
    int64_t now = esp_timer_get_time();
    s_fw_taps = s_fw_tap_us && now - s_fw_tap_us < 1500000 ? s_fw_taps + 1 : 1;
    s_fw_tap_us = now;
    if (muse_settings_developer()) {
        set_text(s_about_note, about_hint());
        return;
    }
    if (s_fw_taps >= DEV_TAPS) {
        if (muse_passcode_guest_blocks()) return;
        muse_settings_set_developer(true);
        sync_dev_row();
        s_fw_taps = 0;
        set_text(s_about_note, "Developer mode on");
        return;
    }
    char buf[48];
    int left = DEV_TAPS - s_fw_taps;
    snprintf(buf, sizeof(buf), "%d more tap%s for developer mode", left, left == 1 ? "" : "s");
    set_text(s_about_note, buf);
}

/* ---------- Home: the v1.0 menu ---------- */

static const page_t WIFI = { &s_wifi, build_wifi_page, NULL };
static const page_t MUSE = { &s_muse, build_muse_page, NULL };
static const page_t BLE = { &s_ble, build_ble_page, NULL };
static const page_t SOUND = { &s_sound, build_sound_page, NULL };
static const page_t SLEEP = { &s_sleep, build_sleep_page, NULL };
static const page_t FACE = { &s_facep, build_face_page, NULL };
static const page_t BATTERY = { &s_battery, build_battery_page, NULL };
static const page_t TALK = { &s_talk, build_talk_page, NULL };
static const page_t ABOUT = { &s_aboutp, build_about_page, CHARM_OR(&SYSTEM, NULL) };
#if CONFIG_MUSE_BOARD_WXM_WG1200
static const page_t WEATHER = { &s_weather, build_weather_page, NULL };
static const page_t WEATHERXM = { &s_weatherxm, build_weatherxm_page, NULL };
#endif

#if CONFIG_MUSE_VIDEO
/* Phone camera: the video view, which asks the phone for a stream. */
static void on_camera(lv_event_t *e)
{
    (void)e;
    muse_video_open();
}
#endif

#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL && !CONFIG_MUSE_CHARM_UI
/* Live call: starts one (back to the face, which shows it) or ends it. */
static void on_call(lv_event_t *e)
{
    (void)e;
    if (muse_call_active()) {
        muse_call_end_from("Live call row");
    } else {
        muse_call_start_from("touch: the Live call row");
        muse_ui_show_face();
    }
}
#endif

#if CONFIG_MUSE_APP_VIEW && !CONFIG_MUSE_APPS_NAV
/* Apps: the launcher of the apps installed on the gadget (muse_app_view.h). */
static void on_apps(lv_event_t *e)
{
    (void)e;
    muse_app_view_home(NULL, false);
}

static void on_apps_sw(lv_event_t *e)
{
    muse_settings_set_apps_on(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));   /* restarts */
}

static void build_apps(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_apps_page = page(tile, "Apps", true, &list);
    switch_row(list, "Run Apps", muse_settings_apps_on(), on_apps_sw);
    if (muse_settings_apps_on()) row(list, LV_SYMBOL_LIST, "Open Apps", NULL, on_apps, NULL);
}

static const page_t APPS = { &s_apps_page, build_apps, NULL };
#endif

#if CONFIG_MUSE_CHARM_OTA
static void check_update(lv_event_t *e)
{
    (void)e;
    charm_start(CHARM_CHECK);
}

static void install_update(lv_event_t *e)
{
    (void)e;
    go_back();
    charm_start(CHARM_INSTALL);
}

static void confirm_update(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    charm_status_t status;
    charm_status(&status);
    if (status.phase != CHARM_AVAILABLE || charm_busy()) return;
    confirm_button("Install Update?", "Keep the charm on until it restarts.", "Install", COLOR_ACCENT, install_update);
}

static void boot_other(lv_event_t *e)
{
    (void)e;
    go_back();
    charm_start(CHARM_SWITCH);
}

static void confirm_switch(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    charm_status_t status;
    charm_status(&status);
    if (!*status.other || charm_busy()) return;
    char detail[80];
    snprintf(detail, sizeof(detail), "%s %s\nKeeps your data.", charm_kind(status.other), status.other);
    confirm_button("Switch Version?", detail, "Restart", COLOR_ACCENT, boot_other);
}

static void on_update_wifi(lv_event_t *e)
{
    (void)e;
    open_page(&WIFI);
}

static void build_update(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_update = page(tile, "Software Update", true, &list);
    lv_obj_set_style_pad_bottom(list, muse_charm_px(16), 0);
    s_update_note = wrapped(list, s_font_label, COLOR_TEXT, "");
    s_progress = progress_bar(list);
    lv_obj_set_hidden(s_progress, true);
    s_update_build = wrapped(list, s_font_value, COLOR_DIM, "");
    lv_obj_set_style_pad_bottom(s_update_build, muse_charm_px(8), 0);
    s_install = button(list, LV_SYMBOL_DOWNLOAD " Download & Install", COLOR_TEXT, confirm_update, NULL);
    muse_charm_main_button(s_install, true);
    s_check = button(list, LV_SYMBOL_REFRESH " Check for Update", COLOR_ACCENT, check_update, &s_check_label);
    s_update_wifi = button(list, LV_SYMBOL_WIFI " Wi-Fi Settings", COLOR_ACCENT, on_update_wifi, NULL);
    muse_charm_main_button(s_update_wifi, true);
    s_switch = button(list, "", COLOR_TEXT, confirm_switch, &s_switch_label);
    group(s_switch);
    s_source = note(list, charm_server_enabled() ? charm_server() : "");
    lv_obj_set_style_pad_top(s_source, muse_charm_px(6), 0);
}

static void tick_update(void)
{
    charm_status_t status;
    charm_status(&status);
    bool busy = charm_busy();
    if (busy) lv_display_trigger_activity(NULL);
    bool writing = status.phase == CHARM_WRITING;
    bool available = status.phase == CHARM_AVAILABLE;
    char buf[48], build[72];
    const char *running = esp_app_get_description()->version, *version = build;
    snprintf(build, sizeof(build), "%s %s", charm_kind(running), running);
    const char *text = "Installed version";
    switch (status.phase) {
    case CHARM_IDLE: break;
    case CHARM_CHECKING: text = "Checking for updates..."; break;
    case CHARM_CURRENT: text = "Up to date"; break;
    case CHARM_AVAILABLE:
        text = "Update available";
        break;
    case CHARM_WRITING:
        snprintf(buf, sizeof(buf), "Downloading %d%%", status.percent);
        text = status.percent == 100 ? "Verifying update..." : buf;
        break;
    case CHARM_RESTARTING: text = "Restarting..."; break;
    case CHARM_FAILED:
        if (status.action != CHARM_ERASE && status.action != CHARM_RESET_PREFS) {
            text = status.message;
            version = "";
        }
        break;
    }
    if (available || writing) {
        unsigned tenths = (status.bytes + 50000) / 100000;
        snprintf(build, sizeof(build), "%s %s   %u.%u MB", charm_kind(status.version), status.version, tenths / 10, tenths % 10);
    }
    bool was_writing = !lv_obj_is_hidden(s_progress);
    if (writing != was_writing) {
        lv_obj_set_hidden(s_progress, !writing);
        lv_obj_set_style_pad_top(s_update_note, writing ? muse_charm_px(38) : 0, 0);
        lv_obj_set_style_pad_bottom(s_update_note, writing ? muse_charm_px(6) : 0, 0);
        lv_obj_set_style_pad_top(s_update_build, writing ? muse_charm_px(6) : 0, 0);
    }
    if (writing && lv_bar_get_value(s_progress) != status.percent)
        lv_bar_set_value(s_progress, status.percent, LV_ANIM_ON);
    set_text(s_update_note, text);
    set_text(s_update_build, version);
    set_text(s_check_label, status.phase == CHARM_FAILED ? "Try Again" :
             status.phase == CHARM_IDLE ? "Check for Update" : "Check Again");
    muse_charm_main_button(s_check, !available);
    lv_obj_set_hidden(s_install, busy || !available);
    muse_wifi_status_t wifi;
    muse_wifi_status(&wifi);
    bool offline = status.phase == CHARM_FAILED && wifi.state != MUSE_WIFI_CONNECTED;
    lv_obj_set_hidden(s_update_wifi, busy || !offline);
    lv_obj_set_hidden(s_check, busy || offline);
    lv_obj_set_hidden(s_switch, busy || !*status.other);
    snprintf(buf, sizeof(buf), "Switch to %s", charm_name(status.other, running));
    set_text(s_switch_label, buf);
    lv_obj_set_hidden(s_source, busy || !charm_server_enabled());
}

static void reset_preferences(lv_event_t *e)
{
    (void)e;
    go_back();
    charm_start(CHARM_RESET_PREFS);
}

static void confirm_preferences(lv_event_t *e)
{
    (void)e;
    if (!charm_busy())
        confirm_action("Reset Preferences?", "Restores defaults. Keeps accounts, passcode, saved networks, apps and files.",
                       "Reset", reset_preferences);
}

static void factory_reset(void)
{
    if (charm_busy()) return;
    go_back();
    charm_start(CHARM_ERASE);
}

static void on_factory_reset(lv_event_t *e)
{
    (void)e;
    if (!charm_busy()) confirm_erase("Erase This Charm?", "Erases your data, SDK token and the other version.", factory_reset);
}

static void build_reset(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_reset = page(tile, "Reset Options", true, &list);
    button(list, "Reset Preferences", COLOR_TEXT, confirm_preferences, NULL);
    button(list, "Factory Reset", COLOR_DANGER, on_factory_reset, NULL);
    s_reset_note = note(list, "");
}

static const page_t UPDATE = { &s_update, build_update, &SYSTEM };
static const page_t RESET_OPTIONS = { &s_reset, build_reset, &SYSTEM };
#endif

#if CONFIG_MUSE_CHARM_UI
static void build_system(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_system = page(tile, "System", true, &list);
    set_charm_icon(icon_row(list, MUSE_ICON_DISPLAY, "Date & Time", &s_home_date, on_nav, (void *)&DATE_TIME),
                   MUSE_CHARM_ICON_SCHEDULE);
#if CONFIG_MUSE_CHARM_OTA
    s_update_row = row(list, LV_SYMBOL_REFRESH, "Software Update", NULL, on_nav, (void *)&UPDATE);
#endif
    icon_row(list, MUSE_ICON_INFO, "About", &s_home_about, on_nav, (void *)&ABOUT);
#if CONFIG_MUSE_CHARM_OTA
    s_reset_row = row(list, LV_SYMBOL_TRASH, "Reset Options", NULL, on_nav, (void *)&RESET_OPTIONS);
    group(s_reset_row);
#endif
    if (muse_board->power_off) {
        icon_row(list, MUSE_ICON_POWER, "Power Off", &s_home_power, on_power_row, NULL);
        row(list, LV_SYMBOL_LOOP, "Restart", NULL, on_restart_row, NULL);
    }
}

static const page_t SYSTEM = { &s_system, build_system, NULL };

#if CONFIG_MUSE_CHARM_TAILNET
static void toggle_tailnet(lv_event_t *e)
{
    muse_tailnet_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static unsigned s_login_generation;

static void refresh_login(const muse_tailnet_status_t *state)
{
    s_login_generation = state->login_generation;
    char url[256];
    muse_tailnet_login_url(url);
    bool valid = url[0] && lv_qrcode_update(s_login_code, url, strlen(url)) == LV_RESULT_OK;
    explicit_bzero(url, sizeof(url));
    lv_obj_set_hidden(s_login_code, !valid);
    set_text(s_login_note, valid ? "Scan with your phone" : "Go back and try again.");
}

static void build_login(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_login = page(tile, "Sign In", true, &list);
    s_login_note = note(list, "Scan with your phone");
    s_login_code = lv_qrcode_create(list);
    lv_qrcode_set_size(s_login_code, muse_charm_px(120));
    lv_qrcode_set_quiet_zone(s_login_code, true);
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    refresh_login(&state);
}

static void build_tailnet(lv_obj_t *tile);
static const page_t TAILNET = { &s_tailnet, build_tailnet, NULL };
static const page_t LOGIN = { &s_login, build_login, &TAILNET };

/* Devices, Networks and DNS are one page, with other rows. */
static const char *const TAILNET_LISTS[] = {
    [MUSE_TAILNET_DEVICES] = "Devices", [MUSE_TAILNET_NETWORKS] = "Networks", [MUSE_TAILNET_DOMAINS] = "DNS",
};
static muse_tailnet_list_t s_tailnet_shown;

/* The rows stay where they are, and only what changed is drawn: someone may be reading. */
static bool fill_tailnet_list(void)
{
    char name[MUSE_TAILNET_TEXT], value[MUSE_TAILNET_TEXT];
    int n = 0;
    for (; muse_tailnet_entry(s_tailnet_shown, n, name, value); n++) {
        lv_obj_t *entry = lv_obj_get_child(s_tailnet_rows, n);
        if (!entry) entry = lv_obj_get_parent(info_row(s_tailnet_rows, ""));
        set_text(lv_obj_get_child(entry, 0), name);
        set_text(lv_obj_get_child(entry, 1), value);
    }
    while ((int)lv_obj_get_child_count(s_tailnet_rows) > n) lv_obj_delete(lv_obj_get_child(s_tailnet_rows, -1));
    return n;
}

static void build_tailnet_list(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_tailnet_list = page(tile, TAILNET_LISTS[s_tailnet_shown], true, &list);
    s_tailnet_rows = column(list);
    fill_tailnet_list();
}

static const page_t TAILNET_LIST = { &s_tailnet_list, build_tailnet_list, &TAILNET };

static void open_tailnet_list(lv_event_t *e)
{
    s_tailnet_shown = (muse_tailnet_list_t)(intptr_t)lv_event_get_user_data(e);
    open_page(&TAILNET_LIST);
}

static lv_obj_t *tailnet_list_row(lv_obj_t *list, muse_tailnet_list_t shown)
{
    lv_obj_t *value;
    row(list, NULL, TAILNET_LISTS[shown], &value, open_tailnet_list, (void *)(intptr_t)shown);
    return value;
}

static void tailnet_value(lv_obj_t *value, bool shown, const char *fmt, int n)
{
    lv_obj_set_hidden(row_card(value), !shown);
    set_val(value, fmt, n);
}

static void sign_in(lv_event_t *e)
{
    (void)e;
    open_page(&LOGIN);
}

static void tick_tailnet(void)
{
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    if (s_current == s_login) {
        if (!state.needs_login || !state.enabled) {
            lv_obj_add_flag(s_login_code, LV_OBJ_FLAG_HIDDEN);
            set_text(s_login_note, state.status);
        } else if (state.login_generation != s_login_generation) {
            refresh_login(&state);
        }
        return;
    }
    if (s_current == s_tailnet_list) {
        if (!fill_tailnet_list()) go_back();   /* the page before says why there is nothing */
        return;
    }
    lv_obj_set_state(s_tailnet_switch, LV_STATE_CHECKED, state.enabled);
    set_text(s_tailnet_status, state.status);
    lv_obj_set_hidden(s_sign_in, !state.needs_login);
    lv_obj_set_hidden(s_sign_out, state.needs_login || !state.identity);
    lv_obj_set_hidden(lv_obj_get_parent(s_tailnet_ip), !state.ip || !state.enabled);
    lv_obj_set_hidden(lv_obj_get_parent(s_tailnet_relay), !state.ip || !state.enabled);
    set_text(s_tailnet_relay, state.relay);
    if (state.ip && state.enabled) {
        char address[16];
        unsigned ip = state.ip;
        snprintf(address, sizeof(address), "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
        set_text(s_tailnet_ip, address);
    }
    tailnet_value(s_tailnet_devices, state.devices, "%d online", state.online);
    tailnet_value(s_tailnet_networks, state.networks, "%d", state.networks);
    tailnet_value(s_tailnet_dns, state.domains, "%d", state.domains);
    int days = (int)((state.expires - time(NULL)) / 86400);
    tailnet_value(s_tailnet_expires, state.ip && state.expires && days < 1000 /* the clock is set */,
                  days > 1 ? "In %d days" : days == 1 ? "In %d day" : "Within a day", days);
    char text[48];
    snprintf(text, sizeof(text), "Only %d of %d devices fit.", state.devices, state.devices + state.left_out);
    set_text(s_tailnet_note, state.help ? state.help : state.left_out > 0 ? text : state.enabled ? "" :
             "Connect to your private network over Wi-Fi.");
}

static void sign_out(lv_event_t *e)
{
    (void)e;
    muse_tailnet_forget();
    go_back();
}

static void confirm_sign_out(lv_event_t *e)
{
    (void)e;
    if (muse_passcode_guest_blocks()) return;
    confirm_action("Sign Out?", "You will need to sign in again to reconnect.", "Sign Out", sign_out);
}

static void build_tailnet(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_tailnet = page(tile, "Tailscale", true, &list);
    s_tailnet_switch = switch_row(list, "Use Tailscale", false, toggle_tailnet);
    s_tailnet_status = info_row(list, "Status");
    s_tailnet_note = note(list, "");
    s_sign_in = button(list, "Sign In", COLOR_ACCENT, sign_in, NULL);
    muse_charm_main_button(s_sign_in, true);
    s_tailnet_devices = tailnet_list_row(list, MUSE_TAILNET_DEVICES);
    group(row_card(s_tailnet_devices));
    s_tailnet_networks = tailnet_list_row(list, MUSE_TAILNET_NETWORKS);
    s_tailnet_dns = tailnet_list_row(list, MUSE_TAILNET_DOMAINS);
    s_tailnet_relay = info_row(list, "Relay");
    group(row_card(s_tailnet_relay));
    s_tailnet_ip = info_row(list, "Tailscale IP");
    s_tailnet_expires = info_row(list, "Sign-In Expires");
    s_sign_out = button(list, "Sign Out", COLOR_DANGER, confirm_sign_out, NULL);
    group(s_sign_out);
}

#endif

#if CONFIG_MUSE_CHARM_TAILNET
bool muse_settings_private_screen(void) { return s_login; }
#endif

#if CONFIG_MUSE_CHARM_UI
/* A PIN or a QR code that another device needs. Both have an end. */
static bool shows_code(void)
{
#if CONFIG_MUSE_CHARM_TAILNET
    if (s_current == s_login && s_login) return !lv_obj_is_hidden(s_login_code);
#endif
#if CONFIG_MUSE_CHARM_OTA
    if (s_current == s_dev && s_dev) return lv_label_get_text(s_wireless_pin)[0];
#endif
    return false;
}
#endif

/* What a guest may not open (Guest Mode): it could harm the charm or change whose it is. */
static bool owners_page(const page_t *page)
{
    static const page_t *const PAGES[] = {
        &PASS, &DEV, &CHARGING, &ACCOUNT,
#if CONFIG_MUSE_CHARM_OTA
        &RESET_OPTIONS,
#endif
#if CONFIG_MUSE_CHARM_TAILNET
        &LOGIN,
#endif
    };
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]); i++) {
        if (PAGES[i] == page) return true;
    }
    return false;
}

/* Wear OS's order: connections, the charm, security and battery, then System; each row left out when the board
 * lacks it. */
static void home_rows(lv_obj_t *list)
{
#if !CONFIG_MUSE_GADGET_BLE_STANDALONE
    if (muse_home_wifi_build()) {
        icon_row(list, MUSE_ICON_WIFI, "Wi-Fi", &s_home_wifi, on_nav, (void *)&WIFI);
    }
#endif
    icon_row(list, MUSE_ICON_BLUETOOTH, "Bluetooth", &s_home_ble, on_nav, (void *)&BLE);
#if CONFIG_MUSE_CHARM_TAILNET
    lv_obj_t *entry = row(list, NULL, "Tailscale", &s_home_tailnet, on_nav, (void *)&TAILNET);
    lv_obj_t *mark = muse_charm_tailnet_icon(entry, s_icon_px, COLOR_ACCENT);
    lv_obj_move_to_index(mark, 0);
#endif
    icon_row(list, MUSE_ICON_HOME, "Muse", &s_home_muse, on_nav, (void *)&MUSE);
    group(icon_row(list, MUSE_ICON_DISPLAY, "Display", &s_home_sleep, on_nav, (void *)&SLEEP));
    s_home_face = icon_row(list, MUSE_ICON_DISPLAY, "Home Screen", NULL, on_nav, (void *)&FACE);
    set_charm_icon(s_home_face, MUSE_CHARM_ICON_HOME_SCREEN);
    lv_obj_set_flag(s_home_face, LV_OBJ_FLAG_HIDDEN, !muse_link_face_available());
    s_home_sound = NULL;
    if (!screen_only()) {
        icon_row(list, MUSE_ICON_VOLUME_UP, "Sound", &s_home_sound, on_nav, (void *)&SOUND);
    }
    if (muse_input_talk_choice()) {
        icon_row(list, MUSE_ICON_MIC, "Talk", &s_home_talk, on_nav, (void *)&TALK);
    }
    s_home_pass = NULL;
    if (muse_passcode_supported()) {
        s_home_pass = icon_row(list, MUSE_ICON_LOCK, "Passcode", &s_home_pass_val, on_nav, (void *)&PASS);
    }
    icon_row(list, MUSE_ICON_BATTERY, "Battery", &s_home_battery, on_nav, (void *)&BATTERY);
#if CONFIG_MUSE_VIDEO
    if (muse_video_supported()) {
        icon_row(list, MUSE_ICON_VIDEOCAM, "Phone Camera", &s_home_camera, on_camera, NULL);
    }
#endif
    lv_obj_t *system = icon_row(list, MUSE_ICON_INFO, "System", NULL, on_nav, (void *)&SYSTEM);
    set_charm_icon(system, MUSE_CHARM_ICON_SETTINGS);
    group(system);
    s_home_dev = icon_row(list, MUSE_ICON_DEVELOPER, "Developer", NULL, on_nav, (void *)&DEV);
    lv_obj_set_flag(s_home_dev, LV_OBJ_FLAG_HIDDEN, !muse_settings_developer());
}
#endif

/* The rows in this order, each left out when the board lacks it (the charm UI: home_rows):
 * Live call, Sound, Display, Passcode, Talk, Battery, Bluetooth, Wi-Fi, Muse, About,
 * Power off, Developer. Sound is left out with no speaker and no mic
 * (screen_only(): the brightness is on Display); with CONFIG_MUSE_APP_VIEW,
 * Apps follows Muse. */
static void build_home(lv_obj_t *tile)
{
    lv_obj_t *list;
    s_home = page(tile, "Settings", false, &list);
    s_home_list = list;
#if CONFIG_MUSE_CHARM_UI
    home_rows(list);
#else
#if CONFIG_MUSE_BOARD_WXM_WG1200
    row(list, LV_SYMBOL_EYE_OPEN, "Weather", &s_home_weather, on_nav, (void *)&WEATHER);
    row(list, LV_SYMBOL_POWER, "WeatherXM", &s_home_weatherxm, on_nav, (void *)&WEATHERXM);
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (muse_call_supported()) {
        icon_row(list, MUSE_ICON_CALL, "Live Call", &s_home_call, on_call, NULL);
    }
#endif
    s_home_sound = NULL;
    if (!screen_only()) {
        icon_row(list, MUSE_ICON_VOLUME_UP, "Sound", &s_home_sound, on_nav, (void *)&SOUND);
    }
    /* The face picker's own row, before Display (never under it),
     * with the Display icon (the Home Screen row); only where the gadget
     * has more than one face (shown by tick_home once the avatar face is).
     * No value: a face's name doesn't fit beside the label on a grown list. */
    s_home_face = icon_row(list, MUSE_ICON_DISPLAY, "Home Screen", NULL, on_nav, (void *)&FACE);
    lv_obj_set_flag(s_home_face, LV_OBJ_FLAG_HIDDEN, !muse_link_face_available());
    icon_row(list, MUSE_ICON_DISPLAY, "Display", &s_home_sleep, on_nav, (void *)&SLEEP);
#if CONFIG_MUSE_UI_THEME
    row(list, LV_SYMBOL_IMAGE, "Appearance", &s_home_appearance, on_nav, (void *)&APPEARANCE);
#endif
#if CONFIG_MUSE_AVATAR_SYNC
    row(list, LV_SYMBOL_IMAGE, "Avatar", &s_home_avatar, on_nav, (void *)&AVATAR);
#endif
    s_home_pass = NULL;
    if (muse_passcode_supported()) {
        /* After Display, On / Off. */
        s_home_pass = icon_row(list, MUSE_ICON_LOCK, "Passcode", &s_home_pass_val, on_nav, (void *)&PASS);
    }
    if (muse_input_talk_choice()) {
        icon_row(list, MUSE_ICON_MIC, "Talk", &s_home_talk, on_nav, (void *)&TALK);
    }
    icon_row(list, MUSE_ICON_BATTERY, "Battery", &s_home_battery, on_nav, (void *)&BATTERY);
    icon_row(list, MUSE_ICON_BLUETOOTH, "Bluetooth", &s_home_ble, on_nav, (void *)&BLE);
#if !CONFIG_MUSE_GADGET_BLE_STANDALONE
    if (muse_home_wifi_build()) {
        icon_row(list, MUSE_ICON_WIFI, "Wi-Fi", &s_home_wifi, on_nav, (void *)&WIFI);
    }
#endif
    icon_row(list, MUSE_ICON_HOME, "Muse", &s_home_muse, on_nav, (void *)&MUSE);
#if CONFIG_MUSE_APP_VIEW && !CONFIG_MUSE_APPS_NAV
    row(list, LV_SYMBOL_LIST, "Apps", NULL, on_nav, (void *)&APPS);
#endif
#if CONFIG_MUSE_VIDEO
    if (muse_video_supported()) {
        icon_row(list, MUSE_ICON_VIDEOCAM, "Phone Camera", &s_home_camera, on_camera, NULL);
    }
#endif
    icon_row(list, MUSE_ICON_INFO, "About", &s_home_about, on_nav, (void *)&ABOUT);
    if (muse_board->power_off) {
        icon_row(list, MUSE_ICON_POWER, "Power Off", &s_home_power, on_power_row, NULL);
        row(list, LV_SYMBOL_REFRESH, "Restart", NULL, on_restart_row, NULL);
    }
    /* Developer: only while Developer mode is on. */
    lv_obj_t *dev = icon_row(list, MUSE_ICON_DEVELOPER, "Developer", NULL, on_nav, (void *)&DEV);
    s_home_dev = dev;
    lv_obj_set_flag(dev, LV_OBJ_FLAG_HIDDEN, !muse_settings_developer());
    s_about = note(list, "");
#endif
}

/* About's version, and on the charm Date & Time's date (its System page), else the IP under Settings' rows (the
 * charm shows it in the network's details). */
static void tick_system(void)
{
    set_text(s_home_about, esp_app_get_description()->version);
#if CONFIG_MUSE_CHARM_UI
    struct tm tm;
    char date[24] = "";
    if (muse_clock_local(&tm)) {
        format_date(&tm, date, sizeof(date));
    }
    set_text(s_home_date, date[0] ? date : "Not set");
#else
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    set_text(s_about, s_home_wifi && w.state == MUSE_WIFI_CONNECTED ? w.ip : "");
#endif
}

static void tick_home(void)
{
#if CONFIG_MUSE_CHARM_TAILNET
    muse_tailnet_status_t tailnet;
    muse_tailnet_status(&tailnet);
    set_text(s_home_tailnet, tailnet.status);
#endif
#if CONFIG_MUSE_UI_THEME
    set_text(s_home_appearance,appearance_name());
#endif
#if CONFIG_MUSE_AVATAR_SYNC
    set_text(s_home_avatar, muse_avatar_source() == MUSE_AVATAR_PERSONAL ? "My Muse" : "Built-in");
#endif
    sync_dev_row();
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    static const char *const WIFI_VALUES[] = { "Off", "Not set", CHARM_OR("Connecting...", "Joining"), "",
                                                CHARM_OR("Can't connect", "Failed"), CHARM_OR("Out of range", "Not nearby") };
    if (s_home_wifi) {
        set_text(s_home_wifi, w.state == MUSE_WIFI_CONNECTED ? w.ssid : WIFI_VALUES[w.state]);
    }

    muse_chat_status_t h;
    muse_chat_status(&h);
    set_text(s_home_muse, muse_chat_state_name(h.state));

    muse_ble_status_t b;
    muse_ble_status(&b);
    set_text(s_home_ble, CHARM_OR(!muse_settings_bluetooth_on(), b.state == MUSE_BLE_OFF) ? "Off"
                         : (b.state == MUSE_BLE_CONNECTED && !s_bt_onoff ? "Connected" : "On"));

    if (!s_home_sound) {
        /* screen_only(): no Sound row */
    } else if (!muse_board->audio_init) {
#if CONFIG_MUSE_BOARD_WXM_WG1200
        set_text(s_home_sound, muse_settings_speaker_on() ? "Buzzer on" : "Muted");
#else
        set_text(s_home_sound, muse_board->mic_init ? "Mic only" : "No audio");
#endif
    } else if (CHARM_OR(!muse_vol_is_muted(), muse_settings_speaker_on())) {
        set_val(s_home_sound, "%d%%", muse_settings_volume());
    } else {
        set_text(s_home_sound, "Muted");
    }
#if CONFIG_MUSE_CHARM_UI
    set_val(s_home_sleep, "%d%%", muse_settings_brightness());
#else
    set_text(s_home_sleep, sleep_name(muse_settings_sleep_s()));
#endif
    bool faces = muse_link_face_available();
    if (faces == lv_obj_has_flag(s_home_face, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(s_home_face, LV_OBJ_FLAG_HIDDEN, !faces);
    }
    if (s_home_pass_val) {
        set_text(s_home_pass_val, muse_passcode_on() ? "On" : "Off");
    }
    if (s_home_talk) {
        static const char *const SHORT[] = { "Both", "Screen", "Button" };
        set_text(s_home_talk, SHORT[muse_settings_talk_mode() % 3]);
    }

    muse_power_t p = muse_state_power();
    char buf[96];
    if (p.battery_pct < 0) {
        strlcpy(buf, "USB", sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), "%s%d%%", p.charging ? LV_SYMBOL_CHARGE " " : "", p.battery_pct);
    }
    set_text(s_home_battery, buf);
#if CONFIG_MUSE_VIDEO
    if (s_home_camera) {
        set_text(s_home_camera, muse_video_has_client() ? "Ready" : "No phone");
    }
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
    wg1200_weather_state_t st;
    wg1200_weather_get_state(&st);
    if (st.outdoor_valid) {
        snprintf(buf, sizeof(buf), "%.1fC / %.0f%%",
                 (double)st.outdoor_temp_c, (double)st.outdoor_humidity_pct);
        set_text(s_home_weather, buf);
    } else if (st.bmp390_valid && !isnan(st.indoor_temp_c)) {
        snprintf(buf, sizeof(buf), "%.1fC %.0fhPa",
                 (double)st.indoor_temp_c, (double)st.indoor_pressure_hpa);
        set_text(s_home_weather, buf);
    } else {
        set_text(s_home_weather, st.sx1262_detected ? "Listening" : "Init");
    }
    set_text(s_home_weatherxm, "Dual-Boot");
#endif

#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (s_home_call) {
        int call_s;
        muse_call_phase_t call = muse_call_phase(&call_s);
        if (call == MUSE_CALL_LIVE) {
            char t[32];
            snprintf(t, sizeof(t), "End %d:%02d", call_s / 60, call_s % 60);
            set_text(s_home_call, t);
        } else {
            set_text(s_home_call, call != MUSE_CALL_NONE ? "End" : muse_call_available() ? "Start" : "No phone");
        }
    }
#endif
#if !CONFIG_MUSE_CHARM_UI
    tick_system();   /* its rows are on Settings itself */
#endif
}

/* ---------- public ---------- */

void muse_settings_ui_build(lv_obj_t *tile)
{
    scale_geometry();
    if (muse_board->round && muse_board->height < 466) {
        s_text_scale = muse_board->height;
    }
    s_tile = tile;
    build_home(tile);
    show(s_home);
}

#if LV_USE_SNAPSHOT
/* Bench screenshots (the console's ui.settings=NAME, muse_input.c): set from
 * the console's task, opened by the LVGL task at the next tick. The names of
 * muse_settings_ui_open(), "home", and "ble" and "sleep" for Bluetooth and
 * Display. */
static const char *const BENCH_PAGES[][2] = {
    { "home", NULL },          { "wifi", "wifi" },         { "muse", "muse" },   { "ble", "bluetooth" },
    { "bluetooth", "bluetooth" }, { "sound", "sound" },    { "sleep", "display" }, { "display", "display" },
    { "battery", "battery" },  { "talk", "talk" },         { "about", "about" }, { "developer", "developer" },
    { "passcode", "passcode" }, { "homescreen", "homescreen" }, { "tests", "tests" }, { "vibration", "vibration" },
#if CONFIG_MUSE_CHARM_UI
    { "datetime", "datetime" },
#endif
#if CONFIG_MUSE_APPS_NAV
    { "activity", "activity" },
#endif
#if CONFIG_MUSE_UI_THEME
    { "appearance", "appearance" },
#endif
#if CONFIG_MUSE_AVATAR_SYNC
    { "avatar", "avatar" },
#endif
};
static volatile int s_bench_open = -1;

bool muse_settings_ui_bench_open(const char *name)
{
    for (int i = 0; i < (int)(sizeof(BENCH_PAGES) / sizeof(BENCH_PAGES[0])); i++) {
        if (!strcmp(name, BENCH_PAGES[i][0])) {
            s_bench_open = i;
            return true;
        }
    }
    return false;
}

static void bench_open_pending(void)
{
    int i = s_bench_open;
    if (i < 0) {
        return;
    }
    s_bench_open = -1;
    muse_settings_ui_go_home();   /* closes the text page and drops the open sub-page */
    if (BENCH_PAGES[i][1]) {
        muse_settings_ui_open(BENCH_PAGES[i][1]);   /* one the board lacks stays on Settings */
    }
}

#if CONFIG_MUSE_AVATAR_SYNC && CONFIG_MUSE_UI_THEME
static atomic_uint s_bench_action;
bool muse_settings_ui_bench_action(const char *action)
{
    unsigned wanted = !strcmp(action,"primary") ? 1 : !strcmp(action,"back") ? 2 : 0;
    unsigned empty = 0;
    return wanted && atomic_compare_exchange_strong(&s_bench_action,&empty,wanted);
}
static void bench_action_pending(void)
{
    unsigned action = atomic_exchange(&s_bench_action,0);
    if (!action) return;
    lv_obj_t *target = NULL;
    if (s_current == s_appearance || s_current == s_avatar) {
        if (action == 2) target = lv_obj_get_user_data(s_current);   /* the title's chevron (named("back")) */
        else target = row_card(s_current == s_appearance ? s_appearance_mode : s_avatar_source);
    }
    if (target) lv_obj_send_event(target,LV_EVENT_CLICKED,NULL);
    printf("@ui_settings_action {\"action\":\"%s\",\"ok\":%s,\"page\":\"%s\"}\n",
           action == 1 ? "primary" : "back",target ? "true" : "false",
           s_current == s_appearance ? "appearance" : s_current == s_avatar ? "avatar" : s_current == s_home ? "home" : "other");
    fflush(stdout);
}
#endif
#endif

void muse_settings_ui_tick(bool visible)
{
    static bool was_visible;
#if LV_USE_SNAPSHOT
    if (visible) {
        bench_open_pending();
#if CONFIG_MUSE_AVATAR_SYNC && CONFIG_MUSE_UI_THEME
        bench_action_pending();
#endif
    }
#endif
    if (visible != was_visible) {
        was_visible = visible;
        /* Only listen to the mic while the Sound page is actually on screen. */
        muse_voice_set_monitor(visible && s_current == mic_page() && !muse_board->epaper && !screen_only());
    }
    if (!visible) {
        return;
    }
    if (s_current == s_home) {
        tick_home();
#if CONFIG_MUSE_CHARM_TAILNET
    } else if (s_current == s_tailnet || s_current == s_tailnet_list || s_current == s_login) {
        tick_tailnet();
#endif
#if CONFIG_MUSE_UI_THEME
    } else if (s_current == s_appearance) {
        tick_appearance();
#endif
#if CONFIG_MUSE_AVATAR_SYNC
    } else if (s_current == s_avatar) {
        tick_avatar();
#endif
    } else if (s_current == s_proxy) {
        tick_proxy();
#if CONFIG_MUSE_CHARM_UI
    } else if (s_current == s_network && s_proxy_saving) {
        show_proxy_type();
#endif
    } else if (s_current == s_wifi || s_current == s_add || s_current == s_saved_page) {
        tick_wifi();
    } else if (s_current == s_muse || s_current == s_account) {
        tick_muse();
    } else if (s_current == s_ble) {
        tick_ble();
#if CONFIG_MUSE_CHARM_UI
    } else if (s_current == s_system) {
        tick_system();
#if CONFIG_MUSE_CHARM_OTA
    } else if (s_current == s_update) {
        tick_update();
    } else if (s_current == s_reset) {
        charm_status_t status;
        charm_status(&status);
        if (status.phase == CHARM_FAILED && (status.action == CHARM_RESET_PREFS || status.action == CHARM_ERASE))
            set_text(s_reset_note, status.message);
        if (status.phase == CHARM_RESTARTING) set_text(s_reset_note, "Restarting...");
#endif
    } else if (s_current == s_date_time) {
        tick_date_time();
    } else if (s_current == s_sync_from) {
        tick_sync_from();
    } else if (s_current == s_zones) {
        tick_zones();
    } else if (s_current == s_region) {
        tick_region();
#endif
    } else if (s_current == s_sound) {
        tick_sound();
#if CONFIG_MUSE_CHARM_UI
    } else if (s_current == s_micp) {
        tick_mic();
#endif
    } else if (s_current == s_rotation) {
        tick_rotation();
    } else if (s_current == s_character) {
        tick_character();
    } else if (s_current == s_sleep || s_current == s_timeout) {
        tick_sleep();
#if CONFIG_MUSE_AMBIENT
    } else if (s_current == s_standby) {
        tick_sleep();
#endif
    } else if (s_current == s_facep) {
        tick_face();
    } else if (s_current == s_battery || s_current == s_usage) {
        tick_battery();
#if CONFIG_MUSE_APPS_NAV
    } else if (s_current == s_activity) {
        tick_activity();
#endif
#if CONFIG_MUSE_CHARM_UI
    } else if (s_current == s_charging) {
        tick_charging();
    } else if (s_current == s_nap_page) {
        tick_nap_page();
    } else if (s_current == s_history_page) {
        tick_history_page();
#endif
    } else if (s_current == s_talk) {
        tick_talk();
    } else if (s_current == s_aboutp) {
        tick_about();
#if CONFIG_MUSE_MOTION_GESTURES && CONFIG_MUSE_BOARD_WAVESHARE_S3_216
    } else if (s_current == s_calibration) {
        set_text(s_calibration_status, muse_motion_calibration_status());
#if CONFIG_MUSE_CHARM_UI
        lv_timer_resume(s_level_timer);
#endif
#endif
    } else if (s_current == s_dev) {
        tick_dev();
    } else if (s_current == s_tests) {
        tick_tests();
    } else if (s_current == s_passp) {
        tick_pass();
    } else if (s_current == s_pass_lockp) {
        tick_pass_lock();
#if MUSE_VIB_TESTS
    } else if (s_current == s_vib) {
        tick_vib();
#endif
    }
#if CONFIG_MUSE_BOARD_WXM_WG1200
    else if (s_current == s_weather) {
        tick_weather();
    } else if (s_current == s_weatherxm) {
        tick_weatherxm();
    }
#endif
}

void muse_settings_ui_open(const char *name)
{
    const struct {
        const char *name;
        const page_t *page;
    } pages[] = {
        { "sound", &SOUND }, { "display", &SLEEP }, { "talk", &TALK }, { "battery", &BATTERY },
        { "bluetooth", &BLE }, { "wifi", &WIFI }, { "muse", &MUSE }, { "about", &ABOUT }, { "developer", &DEV },
        { "passcode", &PASS }, { "homescreen", &FACE },
#if CONFIG_MUSE_CHARM_UI
        { "datetime", &DATE_TIME }, { "system", &SYSTEM }, { "microphone", &MIC },
#endif
#if CONFIG_MUSE_CHARM_TAILNET
        { "tailscale", &TAILNET },
#endif
#if CONFIG_MUSE_CHARM_OTA
        { "update", &UPDATE },
#endif
#if CONFIG_MUSE_APPS_NAV
        { "activity", &ACTIVITY },
#endif
#if CONFIG_MUSE_UI_THEME
        { "appearance", &APPEARANCE },
#endif
#if CONFIG_MUSE_AVATAR_SYNC
        { "avatar", &AVATAR },
#endif
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        if (!strcmp(name, pages[i].name)) {
            if (pages[i].page == &PASS && !muse_passcode_supported()) return;
            if (pages[i].page == &SOUND && screen_only()) return;
            if (pages[i].page == &FACE && !muse_link_face_available()) return;
            open_page(pages[i].page);
            s_shortcut = pages[i].page;
            return;
        }
    }
    if (!strcmp(name, "passcode_lock") && muse_passcode_supported() && muse_passcode_on()) {
        open_page(&PASS);
        open_page(&PASS_LOCK);   /* back goes to Passcode */
        return;
    }
    /* Developer > Tests (> Vibration, only with an actuator), their pages
     * under them built so back goes up the way it would. */
    if (!strcmp(name, "tests") || (!strcmp(name, "vibration") && vib_caps(NULL))) {
        open_page(&DEV);
        open_page(&TESTS);
#if MUSE_VIB_TESTS
        if (name[0] == 'v') {
            open_page(&VIB);
        }
#endif
    }
}

void muse_settings_ui_enter(muse_charm_move_t move)
{
    muse_charm_slide_in(s_current, move);
}

void muse_settings_ui_back(void)
{
    go_back();
}

void muse_settings_ui_go_home(void)
{
    if (s_text) lv_textarea_set_text(s_text_ta, "");   /* don't leave secrets in the widget */
    if (s_home && s_current != s_home) {
        show(s_home);
    }
#if CONFIG_MUSE_CHARM_UI
    if (s_home_list) lv_obj_scroll_to_y(s_home_list, 0, LV_ANIM_OFF);
#endif
}

/* Bench (the console's tap=set.*), on the Sound page: "speaker" (its
 * switch) and "volume<N>" (its slider dragged to N), scrolled into view
 * first. LVGL task. */
/* The named controls of About, Settings, Developer, Tests and Vibration
 * (the bench's tap=set.<name>, the simulator's press=<name>). */
static lv_obj_t *named(const char *what)
{
#if CONFIG_MUSE_CHARM_OTA
    if (!strcmp(what, "update")) return s_current == s_system ? s_update_row : NULL;
    if (!strcmp(what, "reset")) return s_current == s_system ? s_reset_row : NULL;
    if (!strcmp(what, "update.check")) return s_current == s_update ? s_check : NULL;
    if (!strcmp(what, "update.install")) return s_current == s_update ? s_install : NULL;
    if (!strcmp(what, "update.switch")) return s_current == s_update ? s_switch : NULL;
    if (!strcmp(what, "dev.custom")) return s_current == s_dev ? s_custom_switch : NULL;
    if (!strcmp(what, "dev.address")) return s_current == s_dev ? s_address_row : NULL;
#endif
    if (!strcmp(what, "rotation")) return s_current == s_sleep ? s_rotation_row : NULL;
    if (!strcmp(what, "wifi.saved")) return s_current == CHARM_OR(s_advanced, s_wifi) ? s_saved_row : NULL;
    if (!strcmp(what, "wifi.proxy")) return s_current == s_network ? s_proxy_row : NULL;
    if (!strcmp(what, "wifi.forget")) return s_current == s_network ? s_forget_row : NULL;
    if (!strcmp(what, "wifi.add")) return s_current == s_wifi ? s_wifi_add : NULL;
    if (!strncmp(what, "rot.", 4)) {   /* Display > Rotation: rot.auto, rot.0-rot.3, and the popup's rot.confirm */
        if (!strcmp(what + 4, "confirm")) return s_rot_btn_lbl ? lv_obj_get_parent(s_rot_btn_lbl) : NULL;
#if CONFIG_MUSE_AUTO_ROTATE
        if (!strcmp(what + 4, "auto")) return s_rot_auto_check ? row_card(s_rot_auto_check) : NULL;
#endif
        int i = what[4] - '0';
        return i >= 0 && i < 4 && !what[5] && s_rot_checks[i] ? row_card(s_rot_checks[i]) : NULL;
    }
    if (!strcmp(what, "back")) return s_current ? lv_obj_get_user_data(s_current) : NULL;   /* the title's chevron */
    if (!strcmp(what, "link.reset")) return s_link_reset_lbl ? lv_obj_get_parent(s_link_reset_lbl) : NULL;
    if (!strcmp(what, "about.fw")) return s_about_fw ? lv_obj_get_parent(s_about_fw) : NULL;
    if (!strcmp(what, "developer")) return s_home_dev;
    if (!strcmp(what, "dev.switch")) return s_dev_sw;
    if (!strcmp(what, "dev.tests")) return s_dev_tests;
    if (!strcmp(what, "tests.vibration")) return s_tests_vib;
    if (!strcmp(what, "tests.image")) return s_tests_img;
    /* Settings > Passcode: the row, Turn on, the switch, Change, Lock and its two choices. */
    if (!strcmp(what, "passcode")) return s_home_pass;
    /* Settings > Home Screen: the row, Pixel Muse, the avatar face and its Size. */
    if (!strcmp(what, "homescreen")) return s_home_face;
    if (!strcmp(what, "face.pixel")) return s_facep ? s_face_rows[0] : NULL;
    if (!strcmp(what, "face.avatar")) return s_facep ? s_face_rows[1] : NULL;
    if (!strcmp(what, "face.size")) return s_facep ? s_face_size : NULL;
    if (!strcmp(what, "pass.on")) return s_pass_on;
    if (!strcmp(what, "pass.switch")) return s_pass_sw;
    if (!strcmp(what, "pass.change")) return s_pass_change;
    if (!strcmp(what, "pass.lock")) return s_pass_lock;
    if (!strcmp(what, "pass.lock0")) return s_pass_lockp ? s_pass_lock_rows[0] : NULL;
    if (!strcmp(what, "pass.lock1")) return s_pass_lockp ? s_pass_lock_rows[1] : NULL;
#if MUSE_VIB_TESTS
    if (!strncmp(what, "vib.", 4)) {
        const char *v = what + 4;
        if (!strcmp(v, "stop")) return s_vib_stop;
        if (!strcmp(v, "minus")) return s_vib_minus;
        if (!strcmp(v, "plus")) return s_vib_plus;
        if (!strncmp(v, "pulse", 5)) {
            int ms = atoi(v + 5);
            for (int i = 0; i < MGHT_PULSE_COUNT; i++) {
                if (VIB_PULSES[i] == ms) return s_vib_pulse[i];
            }
            return NULL;
        }
        for (int p = MGHT_PRESET_FIRST; p <= MGHT_PRESET_LAST; p++) {
            if (!strcmp(v, mght_preset_name((uint8_t)p, false))) return s_vib_preset[p];
        }
    }
#endif
    return NULL;
}

lv_obj_t *muse_settings_ui_find(const char *what)
{
    lv_obj_t *obj = named(what);
    if (!obj || !s_current || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    lv_obj_t *p = obj;
    while (p && p != s_current) {
        p = lv_obj_get_parent(p);
    }
    if (!p) {
        return NULL;   /* not on the page on show */
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
    lv_obj_update_layout(obj);
    return obj;
}

bool muse_settings_ui_bench_point(const char *what, muse_touch_gesture_t *g)
{
    lv_obj_t *found = muse_settings_ui_find(what);
    if (found) {
        return muse_touch_tap_obj(found, MUSE_TOUCH_TAP_MS, g);
    }
    lv_obj_t *obj = !strcmp(what, "speaker") ? s_spk_sw : !strncmp(what, "volume", 6) ? s_vol_sl : NULL;
    if (!obj || !s_sound || s_current != s_sound) {
        return false;
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
    lv_obj_update_layout(obj);
    if (obj == s_spk_sw) {
        return muse_touch_tap_obj(obj, MUSE_TOUCH_TAP_MS, g);
    }
    return muse_touch_slide_obj(obj, atoi(what + 6), g);
}

bool muse_settings_ui_in_subpage(void)
{
    return s_current != s_home;
}

#if CONFIG_MUSE_BOARD_WXM_WG1200
void muse_settings_ui_open_wg1200_page(const char *name)
{
    if (!s_tile || !s_home) return;
    muse_board->display_lock(-1);
    lv_obj_t *tv = lv_obj_get_parent(s_tile);
    if (tv) {
        lv_tileview_set_tile(tv, s_tile, LV_ANIM_OFF);
    }
    if (s_current != s_home) {
        show(s_home);
    }
    const page_t *target = NULL;
    if (name && strcmp(name, "weather") == 0) {
        target = &WEATHER;
    } else if (name && strcmp(name, "weatherxm") == 0) {
        target = &WEATHERXM;
    }
    if (target) {
        open_page(target);
    }
    muse_settings_ui_tick(true);
    muse_board->display_unlock();
}
#endif

const char *muse_settings_ui_page_name(void)
{
    const struct {
        lv_obj_t *page;
        const char *name;
    } names[] = {
        { s_home, "home" }, { s_wifi, "wifi" }, { s_add, "add" }, { s_saved_page, "saved" },
        { s_network, "network" }, { s_advanced, "advanced" }, { s_muse, "muse" }, { s_ble, "bluetooth" },
        { s_rotation, "rotation" }, { s_gestures, "gestures" }, { s_character, "character" }, { s_timeout, "timeout" },
        { s_calibration, "motion" }, { s_apps_page, "apps" }, { s_account, "account" }, { s_usage, "usage" }, { s_sound, "sound" }, { s_sleep, "sleep" }, { s_battery, "battery" }, { s_confirm, "confirm" },
        { s_text, "text" }, { s_talk, "talk" }, { s_aboutp, "about" }, { s_dev, "developer" },
        { s_tests, "tests" }, { s_vib, "vibration" }, { s_passp, "passcode" }, { s_pass_lockp, "passcode_lock" },
        { s_facep, "homescreen" }, { s_proxy, "proxy" },
#if CONFIG_MUSE_AMBIENT
        { s_standby, "standby" },
#endif
#if CONFIG_MUSE_CHARM_UI
        { s_date_time, "datetime" }, { s_sync_from, "syncfrom" }, { s_zones, "timezone" }, { s_region, "cities" }, { s_picker, "picker" }, { s_system, "system" }, { s_micp, "microphone" }, { s_activity, "activity" },
        { s_charging, "charging" }, { s_nap_page, "deepsleep" }, { s_history_page, "history" },
#if CONFIG_MUSE_CHARM_OTA
        { s_update, "update" }, { s_reset, "reset" },
#endif
#if CONFIG_MUSE_CHARM_TAILNET
        { s_tailnet, "tailscale" }, { s_tailnet_list, "tailscale_list" }, { s_login, "tailscale_login" },
#endif
#endif
#if CONFIG_MUSE_UI_THEME
        { s_appearance, "appearance" },
#endif
#if CONFIG_MUSE_AVATAR_SYNC
        { s_avatar, "avatar" },
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
        { s_weather, "weather" }, { s_weatherxm, "weatherxm" },
#endif
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (names[i].page && names[i].page == s_current) {
            return names[i].name;
        }
    }
    return "?";
}

void muse_settings_ui_geom(muse_settings_ui_geom_t *g)
{
    g->row_h = s_row_h;
    g->list_w = s_list_w;
    g->list_top = s_list_top;
    g->title_top = s_title_top;
    g->pad = s_pad;
    g->icon_px = s_icon_px;
    g->icon_gap = s_icon_gap;
    g->title = s_font_title;
    g->label = s_font_label;
    g->value = s_font_value;
}

lv_obj_t *muse_settings_ui_card(lv_obj_t *parent, muse_icon_t icon, uint32_t icon_color, const char *text,
                                uint32_t text_color, lv_obj_t **value_out, lv_event_cb_t cb, void *user)
{
    lv_obj_t *c = icon_row_line(parent, icon, text, value_out, cb, user);   /* the passcode screens' card: one line */
    muse_icon_set(lv_obj_get_child(c, 0), icon, s_icon_px, icon_color);
    lv_obj_set_style_text_color(lv_obj_get_child(c, 1), lv_color_hex(text_color), 0);
    return c;
}

void muse_settings_ui_card_fit(lv_obj_t *c, int card_w, int trailing)
{
    lv_obj_t *img = lv_obj_get_child(c, 0), *t = lv_obj_get_child(c, 1);
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(t), s_font_label, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int room = card_w - 2 * s_pad - trailing;
    lv_obj_set_flag(img, LV_OBJ_FLAG_HIDDEN, sz.x > room - s_icon_px - s_icon_gap);
    if (sz.x > room) {
        lv_obj_set_style_text_font(t, s_font_value, 0);   /* still too long: the smaller type */
    }
    lv_obj_set_height(t, lv_font_get_line_height(lv_obj_get_style_text_font(t, 0)));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
}
