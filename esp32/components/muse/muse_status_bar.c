#include "muse_status_bar.h"

#include <stdio.h>
#include <string.h>

#include "muse_ble.h"
#include "muse_chat.h"
#include "muse_home.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_vol_show.h"
#include "muse_watch_ui.h"
#include "muse_wifi.h"

#define GAP 6              /* dp between icons */
#define OFF_OPA LV_OPA_30  /* a link that's down: its icon dim, as iOS's empty Wi-Fi arcs */
#define BATTERY_W 22       /* dp: iOS's battery, a rounded outline with a nub, as tall as the Wi-Fi fan */
#define BATTERY_H 11
#define BATTERY_LOW 20     /* %: on battery, the fill turns red at or under it */
#define CHARGING 0x30d158  /* the fill while charging: iOS's green */

static lv_obj_t *s_bar, *s_muted, *s_muse, *s_ble, *s_wifi, *s_pct, *s_battery, *s_fill, *s_bolt, *s_plug;

static lv_obj_t *icon(const char *glyph)
{
    lv_obj_t *l = lv_label_create(s_bar);
    lv_obj_set_style_text_font(l, muse_watch_status_font(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(MUSE_WATCH_ON_SURFACE), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(l, glyph);
    return l;
}

static void shown(lv_obj_t *obj, bool show)
{
    if (show == lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !show);
    }
}

static void build_battery(void)
{
    s_pct = lv_label_create(s_bar);
    muse_watch_text(s_pct, MUSE_WATCH_SECONDARY);
    lv_obj_set_style_translate_y(s_pct, 0, 0);   /* centred by the row, as the icons are */
    lv_obj_set_style_text_color(s_pct, lv_color_hex(MUSE_WATCH_ON_SURFACE), 0);
    lv_label_set_text(s_pct, "");

    int stroke = muse_watch_px(1);
    s_battery = lv_obj_create(s_bar);
    lv_obj_remove_style_all(s_battery);
    lv_obj_set_size(s_battery, muse_watch_px(BATTERY_W), muse_watch_px(BATTERY_H));
    lv_obj_set_style_border_width(s_battery, stroke, 0);
    lv_obj_set_style_border_color(s_battery, lv_color_hex(MUSE_WATCH_ON_SURFACE), 0);
    lv_obj_set_style_border_opa(s_battery, LV_OPA_50, 0);
    lv_obj_set_style_radius(s_battery, muse_watch_px(3), 0);
    lv_obj_set_style_pad_all(s_battery, stroke, 0);
    lv_obj_remove_flag(s_battery, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_fill = lv_obj_create(s_battery);
    lv_obj_remove_style_all(s_fill);
    lv_obj_set_height(s_fill, lv_pct(100));
    lv_obj_set_style_radius(s_fill, muse_watch_px(2), 0);
    lv_obj_set_style_bg_opa(s_fill, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *nub = lv_obj_create(s_battery);   /* outside the outline, on its right */
    lv_obj_remove_style_all(nub);
    lv_obj_add_flag(nub, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_size(nub, muse_watch_px(1) + stroke, muse_watch_px(4));
    lv_obj_set_style_radius(nub, stroke, 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(nub, lv_color_hex(MUSE_WATCH_ON_SURFACE), 0);
    lv_obj_align(nub, LV_ALIGN_RIGHT_MID, muse_watch_px(1) + 2 * stroke, 0);
    lv_obj_add_flag(s_battery, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_margin_right(s_battery, muse_watch_px(1) + stroke, 0);   /* room for the nub */

    s_bolt = icon(MUSE_WATCH_ICON_BOLT);
    s_plug = icon(MUSE_WATCH_ICON_POWER);   /* no battery: on USB power */
}

void muse_status_bar_build(lv_obj_t *parent, int top)
{
    s_bar = lv_obj_create(parent);
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_size(s_bar, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_bar, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_bar, muse_watch_px(GAP), 0);
    lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_bar, LV_ALIGN_TOP_RIGHT, -muse_watch_px(MUSE_WATCH_INSET_SIDE), top);

    s_muted = icon(MUSE_WATCH_ICON_VOLUME_OFF);
    s_muse = icon(MUSE_WATCH_ICON_CLOUD_OFF);
    lv_obj_set_style_text_color(s_muse, lv_color_hex(MUSE_WATCH_ERROR), 0);
    s_ble = icon(MUSE_WATCH_ICON_BLUETOOTH);
    if (muse_home_wifi_build()) {
        s_wifi = muse_watch_wifi_bars(s_bar, muse_watch_status_font(), MUSE_WATCH_ON_SURFACE);
    }
    build_battery();
    muse_status_bar_tick();
}

static void tick_battery(void)
{
    muse_power_t p = muse_state_power();
    bool none = p.battery_pct < 0;
    shown(s_pct, !none);
    shown(s_battery, !none);
    shown(s_bolt, !none && p.charging);
    shown(s_plug, none);
    if (none) {
        return;
    }
    char text[16];
    snprintf(text, sizeof(text), "%d%%", p.battery_pct);
    if (strcmp(lv_label_get_text(s_pct), text)) {
        lv_label_set_text(s_pct, text);
    }
    int pct = p.battery_pct > 100 ? 100 : p.battery_pct;
    int w = lv_obj_get_content_width(s_battery) * pct / 100;
    if (lv_obj_get_width(s_fill) != w) {
        lv_obj_set_width(s_fill, w);
    }
    uint32_t color = p.charging ? CHARGING : !p.usb && pct <= BATTERY_LOW ? MUSE_WATCH_ERROR : MUSE_WATCH_ON_SURFACE;
    if (!lv_color_eq(lv_obj_get_style_bg_color(s_fill, 0), lv_color_hex(color))) {
        lv_obj_set_style_bg_color(s_fill, lv_color_hex(color), 0);
    }
}

void muse_status_bar_tick(void)
{
    if (!s_bar) {
        return;
    }
    shown(s_muted, muse_vol_muted(muse_settings_speaker_on(), muse_settings_volume()));

    muse_chat_status_t chat;
    muse_chat_status(&chat);
    shown(s_muse, chat.state == MUSE_CHAT_OFFLINE || chat.state == MUSE_CHAT_UNREACHABLE);

    muse_ble_status_t ble;
    muse_ble_status(&ble);
    bool trusted = muse_passcode_trusted();
    const char *glyph = trusted ? MUSE_WATCH_ICON_PHONELINK_LOCK : MUSE_WATCH_ICON_BLUETOOTH;
    if (strcmp(lv_label_get_text(s_ble), glyph)) {
        lv_label_set_text(s_ble, glyph);
    }
    lv_opa_t opa = ble.state == MUSE_BLE_CONNECTED ? LV_OPA_COVER : OFF_OPA;
    if (lv_obj_get_style_text_opa(s_ble, 0) != opa) {
        lv_obj_set_style_text_opa(s_ble, opa, 0);
    }

    if (s_wifi) {
        muse_wifi_status_t w;
        muse_wifi_status(&w);
        muse_watch_wifi_bars_set(s_wifi, w.state == MUSE_WIFI_CONNECTED ? muse_watch_wifi_level(w.rssi)
                                         : w.state == MUSE_WIFI_OFF   ? -1
                                                                      : 0);
    }
    tick_battery();
}
