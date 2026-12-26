#include "muse_quick_ui.h"

#include "muse_battery.h"
#include "muse_ble.h"
#include "muse_board.h"
#include "muse_home.h"
#include "muse_passcode.h"
#include "muse_passcode_ui.h"
#include "muse_settings.h"
#include "muse_settings_ui.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_vol_show.h"
#include "muse_charm_ui.h"

typedef enum { WIFI, BLUETOOTH, SPEAKER, BRIGHTNESS, SLEEP, LOCK, SAVER, SETTINGS, POWER, BUTTONS } button_t;

#define TITLE "Quick Settings"
#define NO_PASSCODE "Set a passcode in Settings"

static lv_obj_t *s_buttons[BUTTONS], *s_title;

/* A hint takes the title's place, dimmer, until the next tap. */
static void hint(const char *text)
{
    lv_label_set_text(s_title, text ? text : TITLE);
    lv_obj_set_style_text_color(s_title, lv_color_hex(text ? MUSE_CHARM_ON_SURFACE_VARIANT : MUSE_CHARM_ON_BACKGROUND), 0);
}

/* One that can't be used now is dimmed; a tap says why. */
static void usable(lv_obj_t *button, bool can)
{
    lv_opa_t opacity = can ? LV_OPA_COVER : LV_OPA_40;
    if (lv_obj_get_style_opa(button, 0) != opacity) {
        lv_obj_set_style_opa(button, opacity, 0);
    }
}

static void on_button(lv_event_t *e)
{
    hint(NULL);
    switch ((button_t)(intptr_t)lv_event_get_user_data(e)) {
    case WIFI:
        muse_settings_set_wifi_on(!muse_settings_wifi_on());
        break;
    case BLUETOOTH: {
        muse_ble_status_t link;
        muse_ble_status(&link);
        bool on = !muse_settings_bluetooth_on();
        muse_settings_set_bluetooth_on(on);
        if (!on && link.state == MUSE_BLE_CONNECTED) hint("Phone disconnected");
        break;
    }
    case SPEAKER:
        muse_vol_mute(!muse_vol_is_muted());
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
        if (muse_passcode_guest()) {
            muse_passcode_ui_flow(MUSE_PASS_FLOW_GUEST, NULL);
            return;
        }
        if (!muse_passcode_on()) {
            hint(NO_PASSCODE);
            break;
        }
        muse_ui_show_face();
        muse_passcode_lock_now();
        return;
    case SAVER:
        if (muse_state_power().usb) {
            hint("Works on battery only");
            break;
        }
        muse_battery_set_saver(!muse_battery_saver());
        break;
    case SETTINGS:
        muse_ui_open_settings();
        return;
    case POWER:
        muse_ui_power_menu_show();
        return;
    default:
        break;
    }
    muse_quick_ui_refresh();
}

/* Held, a button opens what it's about. Lock starts Guest Mode, and ends it as a tap does. */
static void on_hold(lv_event_t *e)
{
    hint(NULL);
    switch ((button_t)(intptr_t)lv_event_get_user_data(e)) {
    case WIFI:
        muse_ui_open_settings();
        muse_settings_ui_open("wifi");
        break;
    case BLUETOOTH:
        muse_ui_open_settings();
        muse_settings_ui_open("bluetooth");
        break;
    case SPEAKER:
        muse_home_volume_by(NULL);
        break;
    case LOCK:
        if (muse_passcode_guest()) {
            on_button(e);
            return;
        }
        hint(muse_passcode_ui_guest_start() ? "Guest Mode on. Tap to end" : NO_PASSCODE);
        muse_quick_ui_refresh();
        break;
    default:
        muse_home_brightness();
        break;
    }
}

void muse_quick_ui_refresh(void)
{
    if (!s_title) {
        return;
    }
    bool wifi = muse_settings_wifi_on(), ble = muse_settings_bluetooth_on(), speaker = !muse_vol_is_muted();
    muse_charm_icon_toggle_set(s_buttons[WIFI], wifi ? MUSE_CHARM_ICON_WIFI : MUSE_CHARM_ICON_WIFI_OFF, wifi);
    muse_charm_icon_toggle_set(s_buttons[BLUETOOTH], ble ? MUSE_CHARM_ICON_BLUETOOTH : MUSE_CHARM_ICON_BLUETOOTH_DISABLED,
                               ble);
    muse_charm_icon_toggle_set(s_buttons[SPEAKER], speaker ? MUSE_CHARM_ICON_VOLUME_UP : MUSE_CHARM_ICON_VOLUME_OFF,
                               speaker);
    /* The phone keeping the charm unlocked (Keep Unlocked Near iPhone): its lock shows the phone's link. */
    bool guest = muse_passcode_guest();
    muse_charm_icon_toggle_set(s_buttons[LOCK], guest                     ? MUSE_CHARM_ICON_PERSON
                                                : muse_passcode_trusted() ? MUSE_CHARM_ICON_PHONELINK_LOCK
                                                                          : MUSE_CHARM_ICON_LOCK, guest);
    muse_charm_icon_toggle_set(s_buttons[SAVER], MUSE_CHARM_ICON_BATTERY_SAVER, muse_battery_saver());
    usable(s_buttons[LOCK], muse_passcode_on());
    usable(s_buttons[SAVER], !muse_state_power().usb);
}

void muse_quick_ui_build(lv_obj_t *panel)
{
    static const char *const ICONS[BUTTONS] = {
        [WIFI] = MUSE_CHARM_ICON_WIFI,         [BLUETOOTH] = MUSE_CHARM_ICON_BLUETOOTH,
        [SPEAKER] = MUSE_CHARM_ICON_VOLUME_UP, [BRIGHTNESS] = MUSE_CHARM_ICON_BRIGHTNESS_6,
        [SLEEP] = MUSE_CHARM_ICON_BEDTIME,     [LOCK] = MUSE_CHARM_ICON_LOCK,
        [SAVER] = MUSE_CHARM_ICON_BATTERY_SAVER,
        [SETTINGS] = MUSE_CHARM_ICON_SETTINGS, [POWER] = MUSE_CHARM_ICON_POWER_SETTINGS_NEW,
    };
    /* The icon buttons' names, as tests and the bench find them (>ui?name=quick.wifi). */
    static const char *const NAMES[BUTTONS] = {
        [WIFI] = "quick.wifi",         [BLUETOOTH] = "quick.bluetooth", [SPEAKER] = "quick.speaker",
        [BRIGHTNESS] = "quick.brightness", [SLEEP] = "quick.sleep",     [LOCK] = "quick.lock",
        [SAVER] = "quick.saver",
        [SETTINGS] = "quick.settings", [POWER] = "quick.power",
    };
    muse_charm_top_bar(panel);   /* the battery is the status bar's */
    s_title = muse_charm_title(panel, TITLE);

    int gap = muse_charm_px(8);
    lv_obj_t *grid = lv_obj_create(panel);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, 3 * muse_charm_px(MUSE_CHARM_ICON_TOGGLE) + 2 * gap, LV_SIZE_CONTENT);   /* 3 a row */
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(grid, gap, 0);
    lv_obj_set_style_pad_column(grid, gap, 0);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, muse_charm_content_top());   /* where a list's first row is */
    for (int i = 0; i < BUTTONS; i++) {
        if (i == POWER && !muse_board->power_off) {
            continue;   /* a board that can't cut its own power */
        }
        s_buttons[i] = muse_charm_icon_toggle(grid, ICONS[i]);
        lv_obj_set_name_static(s_buttons[i], NAMES[i]);
        bool holds = i <= BRIGHTNESS || i == LOCK;   /* no tap after a hold */
        lv_obj_add_event_cb(s_buttons[i], on_button, holds ? LV_EVENT_SHORT_CLICKED : LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (holds) lv_obj_add_event_cb(s_buttons[i], on_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    }

    muse_quick_ui_refresh();
}
