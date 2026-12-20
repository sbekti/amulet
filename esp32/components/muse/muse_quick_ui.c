#include "muse_quick_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "muse_ble.h"
#include "muse_board.h"
#include "muse_input.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_settings_ui.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_watch_ui.h"

#define CONFIRM_US 3000000   /* power off: the second tap within 3 s, as Settings has it */

typedef enum { WIFI, BLUETOOTH, SPEAKER, BRIGHTNESS, SLEEP, LOCK, SETTINGS, POWER, BUTTONS } button_t;

static lv_obj_t *s_buttons[BUTTONS], *s_battery, *s_hint;
static int64_t s_power_armed_us;

static void hint(const char *text)
{
    lv_label_set_text(s_hint, text ? text : "");
}

static void on_button(lv_event_t *e)
{
    button_t which = (button_t)(intptr_t)lv_event_get_user_data(e);
    if (which != POWER) {
        s_power_armed_us = 0;
    }
    hint(NULL);
    switch (which) {
    case WIFI:
        muse_settings_set_wifi_on(!muse_settings_wifi_on());
        break;
    case BLUETOOTH:   /* the phone's link: its page, as Wear's connectivity button opens it */
        muse_ui_open_settings();
        muse_settings_ui_open("bluetooth");
        return;
    case SPEAKER:
        muse_settings_set_speaker_on(!muse_settings_speaker_on());
        break;
    case BRIGHTNESS:
        muse_ui_open_settings();
        muse_settings_ui_open("display");
        return;
    case SLEEP:
        muse_ui_show_face();
        muse_state_set_asleep(true);
        return;
    case LOCK:
        if (!muse_passcode_on()) {
            hint("Set a passcode in Settings");
            break;
        }
        muse_ui_show_face();
        muse_passcode_lock_now();
        return;
    case SETTINGS:
        muse_ui_open_settings();
        return;
    case POWER: {
        int64_t now = esp_timer_get_time();
        if (muse_board->power_off_battery_only && !muse_state_on_battery_real()) {
            s_power_armed_us = 0;
            hint("Unplug first");
            break;
        }
        if (s_power_armed_us && now - s_power_armed_us < CONFIRM_US) {
            s_power_armed_us = 0;
            muse_ui_show_face();
            muse_input_request_power_off();
            return;
        }
        s_power_armed_us = now;
        hint("Tap again to power off");
        break;
    }
    default:
        break;
    }
    muse_quick_ui_refresh();
}

static void battery_line(void)
{
    char text[32];
    muse_power_t p = muse_state_power();
    if (p.battery_pct < 0) {
        strlcpy(text, p.usb ? "USB power" : "", sizeof(text));
    } else {
        snprintf(text, sizeof(text), "%d%%%s", p.battery_pct, p.charging ? " \xC2\xB7 Charging" : "");
    }
    if (strcmp(lv_label_get_text(s_battery), text)) {
        lv_label_set_text(s_battery, text);
    }
}

void muse_quick_ui_refresh(void)
{
    if (!s_battery) {
        return;
    }
    battery_line();
    muse_ble_status_t link;
    muse_ble_status(&link);
    bool wifi = muse_settings_wifi_on(), ble = link.state == MUSE_BLE_CONNECTED, speaker = muse_settings_speaker_on();
    muse_watch_icon_toggle_set(s_buttons[WIFI], wifi ? MUSE_WATCH_ICON_WIFI : MUSE_WATCH_ICON_WIFI_OFF, wifi);
    muse_watch_icon_toggle_set(s_buttons[BLUETOOTH], ble ? MUSE_WATCH_ICON_BLUETOOTH : MUSE_WATCH_ICON_BLUETOOTH_DISABLED,
                               ble);
    muse_watch_icon_toggle_set(s_buttons[SPEAKER], speaker ? MUSE_WATCH_ICON_VOLUME_UP : MUSE_WATCH_ICON_VOLUME_OFF,
                               speaker);
    /* The phone keeping the watch unlocked (Keep Unlocked Near iPhone): its lock shows the phone's link. */
    muse_watch_icon_toggle_set(s_buttons[LOCK], muse_passcode_trusted() ? MUSE_WATCH_ICON_PHONELINK_LOCK
                                                                         : MUSE_WATCH_ICON_LOCK, false);
    lv_opa_t opacity = muse_passcode_on() ? LV_OPA_COVER : LV_OPA_40;
    if (lv_obj_get_style_opa(s_buttons[LOCK], 0) != opacity) {
        lv_obj_set_style_opa(s_buttons[LOCK], opacity, 0);
    }
    if (s_buttons[POWER]) {
        bool armed = s_power_armed_us && esp_timer_get_time() - s_power_armed_us < CONFIRM_US;
        if (!armed && s_power_armed_us) {
            s_power_armed_us = 0;
            hint(NULL);
        }
        lv_color_t bg = lv_color_hex(armed ? MUSE_WATCH_ERROR : MUSE_WATCH_SURFACE);
        if (lv_color_eq(lv_obj_get_style_bg_color(s_buttons[POWER], 0), bg)) {
            return;
        }
        lv_obj_set_style_bg_color(s_buttons[POWER], bg, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_buttons[POWER], 0),
                                    lv_color_hex(armed ? MUSE_WATCH_ON_PRIMARY : MUSE_WATCH_ON_SURFACE_VARIANT), 0);
    }
}

void muse_quick_ui_build(lv_obj_t *panel)
{
    static const char *const ICONS[BUTTONS] = {
        [WIFI] = MUSE_WATCH_ICON_WIFI,         [BLUETOOTH] = MUSE_WATCH_ICON_BLUETOOTH,
        [SPEAKER] = MUSE_WATCH_ICON_VOLUME_UP, [BRIGHTNESS] = MUSE_WATCH_ICON_BRIGHTNESS_6,
        [SLEEP] = MUSE_WATCH_ICON_BEDTIME,     [LOCK] = MUSE_WATCH_ICON_LOCK,
        [SETTINGS] = MUSE_WATCH_ICON_SETTINGS, [POWER] = MUSE_WATCH_ICON_POWER_SETTINGS_NEW,
    };
    lv_obj_align(muse_watch_time(panel), LV_ALIGN_TOP_MID, 0, muse_watch_px(MUSE_WATCH_EDGE));   /* as in a list */

    int gap = muse_watch_px(8);
    lv_obj_t *column = lv_obj_create(panel);
    lv_obj_remove_style_all(column);
    lv_obj_set_size(column, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(column, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(column, gap, 0);
    lv_obj_remove_flag(column, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(column);

    s_battery = lv_label_create(column);
    muse_watch_text(s_battery, MUSE_WATCH_TITLE);
    lv_obj_set_style_text_color(s_battery, lv_color_hex(MUSE_WATCH_ON_SURFACE), 0);
    lv_obj_set_style_min_height(s_battery, lv_font_get_line_height(muse_watch_font(MUSE_WATCH_TITLE)), 0);
    lv_label_set_text(s_battery, "");

    lv_obj_t *grid = lv_obj_create(column);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, 3 * muse_watch_px(MUSE_WATCH_ICON_TOGGLE) + 2 * gap, LV_SIZE_CONTENT);   /* 3 a row */
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(grid, gap, 0);
    lv_obj_set_style_pad_column(grid, gap, 0);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < BUTTONS; i++) {
        if (i == POWER && !muse_board->power_off) {
            continue;   /* a board that can't cut its own power */
        }
        s_buttons[i] = muse_watch_icon_toggle(grid, ICONS[i]);
        lv_obj_add_event_cb(s_buttons[i], on_button, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }

    s_hint = lv_label_create(column);
    muse_watch_text(s_hint, MUSE_WATCH_SECONDARY);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(MUSE_WATCH_ON_SURFACE_VARIANT), 0);
    lv_obj_set_style_min_height(s_hint, lv_font_get_line_height(muse_watch_font(MUSE_WATCH_SECONDARY)), 0);
    hint(NULL);   /* an empty line, held: the buttons don't move when it says something */
    muse_quick_ui_refresh();
}

#if CONFIG_MUSE_BENCH_IMAGE
bool muse_quick_ui_bench_point(const char *button, muse_touch_gesture_t *g)
{
    static const char *const NAMES[BUTTONS] = { "wifi", "bluetooth", "speaker", "brightness",
                                                "sleep", "lock", "settings", "power" };
    for (int i = 0; i < BUTTONS; i++) {
        if (!strcmp(button, NAMES[i])) {
            return s_buttons[i] && lv_obj_is_visible(s_buttons[i]) && muse_touch_tap_obj(s_buttons[i], MUSE_TOUCH_TAP_MS, g);
        }
    }
    return false;
}
#endif
