#include "muse_status_bar.h"

#include <stdio.h>
#include <string.h>

#include "muse_battery.h"
#include "muse_ble.h"
#include "muse_chat.h"
#include "muse_home.h"
#include "muse_motion.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_vol_show.h"
#include "muse_charm_ui.h"
#include "muse_wifi.h"
#if CONFIG_MUSE_CHARM_TAILNET
#include "muse_tailnet.h"
#endif

#define GAP 6              /* dp between icons */
#define OFF_OPA LV_OPA_30  /* a link that's down: its icon dim, as iOS's empty Wi-Fi arcs */
#define BATTERY_W 22       /* dp: iOS's battery, a rounded outline with a nub, as tall as the Wi-Fi fan */
#define BATTERY_H 11
#define BATTERY_LOW 20     /* %: on battery, the fill turns red at or under it */
#define SAVER 0xffd60a     /* the fill with Battery Saver: iOS's yellow */
#define TICK_MS 1000

/* The bar's children, left to right. */
enum { MUTED, MUSE, BLE, WIFI,
#if CONFIG_MUSE_CHARM_TAILNET
       TAILNET,
#endif
       PCT, BATTERY, BOLT, PLUS, PLUG };

static lv_obj_t *icon(lv_obj_t *bar, const char *glyph)
{
    lv_obj_t *l = lv_label_create(bar);
    lv_obj_set_style_text_font(l, muse_charm_status_font(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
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

static void text(lv_obj_t *bar, const char *s)
{
    lv_obj_t *l = lv_label_create(bar);
    muse_charm_text(l, MUSE_CHARM_SECONDARY);
    lv_obj_set_style_translate_y(l, 0, 0);   /* centred by the row, as the icons are */
    lv_obj_set_style_text_color(l, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
    lv_label_set_text(l, s);
}

static void build_battery(lv_obj_t *bar)
{
    text(bar, "");

    int stroke = muse_charm_px(1);
    lv_obj_t *battery = lv_obj_create(bar);
    lv_obj_remove_style_all(battery);
    lv_obj_set_size(battery, muse_charm_px(BATTERY_W), muse_charm_px(BATTERY_H));
    lv_obj_set_style_border_width(battery, stroke, 0);
    lv_obj_set_style_border_color(battery, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
    lv_obj_set_style_border_opa(battery, LV_OPA_50, 0);
    lv_obj_set_style_radius(battery, muse_charm_px(3), 0);
    lv_obj_set_style_pad_all(battery, stroke, 0);
    lv_obj_remove_flag(battery, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(battery, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_margin_right(battery, muse_charm_px(1) + stroke, 0);   /* room for the nub */
    lv_obj_t *fill = lv_obj_create(battery);
    lv_obj_remove_style_all(fill);
    lv_obj_set_height(fill, lv_pct(100));
    lv_obj_set_style_radius(fill, muse_charm_px(2), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_remove_flag(fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *nub = lv_obj_create(battery);   /* outside the outline, on its right */
    lv_obj_remove_style_all(nub);
    lv_obj_add_flag(nub, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(nub, muse_charm_px(1) + stroke, muse_charm_px(4));
    lv_obj_set_style_radius(nub, stroke, 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(nub, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
    lv_obj_align(nub, LV_ALIGN_RIGHT_MID, muse_charm_px(1) + 2 * stroke, 0);

    icon(bar, MUSE_CHARM_ICON_BOLT);
    text(bar, "+");   /* Battery Saver */
    icon(bar, MUSE_CHARM_ICON_POWER);   /* no battery: on USB power */
}

static void tick_battery(lv_obj_t *bar)
{
    lv_obj_t *pct_l = lv_obj_get_child(bar, PCT), *battery = lv_obj_get_child(bar, BATTERY);
    muse_power_t p = muse_state_power();
    bool none = p.battery_pct < 0, saver = muse_battery_saver();
    bool percentage = !none && muse_settings_battery_percent();
#if CONFIG_MUSE_CHARM_TAILNET
    /* Reserve the clock's column when all the optional indicators are present. */
    int badges = !lv_obj_is_hidden(lv_obj_get_child(bar, MUTED)) +
                 !lv_obj_is_hidden(lv_obj_get_child(bar, MUSE)) +
                 !lv_obj_is_hidden(lv_obj_get_child(bar, TAILNET)) + (p.charging || saver);
    percentage = percentage && badges < 3;
#endif
    shown(pct_l, percentage);
    shown(battery, !none);
    shown(lv_obj_get_child(bar, BOLT), !none && p.charging);
    shown(lv_obj_get_child(bar, PLUS), saver);
    shown(lv_obj_get_child(bar, PLUG), none);
    if (none) {
        return;
    }
    char text[16];
    snprintf(text, sizeof(text), "%d%%", p.battery_pct);
    if (strcmp(lv_label_get_text(pct_l), text)) {
        lv_label_set_text(pct_l, text);
    }
    int pct = p.battery_pct > 100 ? 100 : p.battery_pct;
    lv_obj_t *fill = lv_obj_get_child(battery, 0);
    if (lv_obj_get_style_width(fill, 0) != lv_pct(pct)) {
        lv_obj_set_width(fill, lv_pct(pct));
    }
    uint32_t color = p.charging || p.charge_done        ? MUSE_CHARM_CHARGING
                     : saver                            ? SAVER
                     : !p.usb && pct <= BATTERY_LOW     ? MUSE_CHARM_ERROR
                                                        : MUSE_CHARM_ON_SURFACE;
    if (!lv_color_eq(lv_obj_get_style_bg_color(fill, 0), lv_color_hex(color))) {
        lv_obj_set_style_bg_color(fill, lv_color_hex(color), 0);
    }
}

static void tick(lv_obj_t *bar)
{
    bool speaker = muse_settings_speaker_on() && !muse_motion_quiet();   /* face down mutes too (Flip to Mute) */
    shown(lv_obj_get_child(bar, MUTED), muse_vol_muted(speaker, muse_settings_volume()));

    muse_chat_status_t chat;
    muse_chat_status(&chat);
    shown(lv_obj_get_child(bar, MUSE), chat.state == MUSE_CHAT_OFFLINE || chat.state == MUSE_CHAT_UNREACHABLE);

    lv_obj_t *ble_l = lv_obj_get_child(bar, BLE);
    muse_ble_status_t ble;
    muse_ble_status(&ble);
    const char *glyph = muse_passcode_trusted() ? MUSE_CHARM_ICON_PHONELINK_LOCK : MUSE_CHARM_ICON_BLUETOOTH;
    if (strcmp(lv_label_get_text(ble_l), glyph)) {
        lv_label_set_text(ble_l, glyph);
    }
    lv_opa_t opa = ble.state == MUSE_BLE_CONNECTED ? LV_OPA_COVER : OFF_OPA;
    if (lv_obj_get_style_text_opa(ble_l, 0) != opa) {
        lv_obj_set_style_text_opa(ble_l, opa, 0);
    }

    if (muse_home_wifi_build()) {
        muse_wifi_status_t w;
        muse_wifi_status(&w);
        muse_charm_wifi_bars_set(lv_obj_get_child(bar, WIFI), w.state == MUSE_WIFI_CONNECTED ? muse_charm_wifi_level(w.rssi)
                                                               : w.state == MUSE_WIFI_OFF   ? -1
                                                                                            : 0);
    }
#if CONFIG_MUSE_CHARM_TAILNET
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    lv_obj_t *mark = lv_obj_get_child(bar, TAILNET);
    shown(mark, state.enabled);
    /* Connecting, the logo and the gray dots take turns, a tick each. */
    bool logo = state.ip || state.problem || (state.connecting && lv_obj_has_state(mark, LV_STATE_DISABLED));
    muse_charm_tailnet_icon_set(mark, logo, state.problem ? MUSE_CHARM_ERROR : MUSE_CHARM_ON_SURFACE);
#endif
    tick_battery(bar);
}

static void on_tick(lv_timer_t *t)
{
    tick(lv_timer_get_user_data(t));
}

static void on_deleted(lv_event_t *e)
{
    lv_timer_delete(lv_event_get_user_data(e));
}

lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, muse_charm_px(GAP), 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(bar, LV_ALIGN_TOP_RIGHT, -muse_charm_px(MUSE_CHARM_INSET_SIDE),
                 mid - lv_font_get_line_height(muse_charm_status_font()) / 2);

    icon(bar, MUSE_CHARM_ICON_VOLUME_OFF);
    lv_obj_set_style_text_color(icon(bar, MUSE_CHARM_ICON_CLOUD_OFF), lv_color_hex(MUSE_CHARM_ERROR), 0);
    icon(bar, MUSE_CHARM_ICON_BLUETOOTH);
    lv_obj_t *wifi = muse_charm_wifi_bars(bar, muse_charm_status_font(), MUSE_CHARM_ON_SURFACE);
    lv_obj_set_flag(wifi, LV_OBJ_FLAG_HIDDEN, !muse_home_wifi_build());
#if CONFIG_MUSE_CHARM_TAILNET
    muse_charm_tailnet_icon(bar, muse_charm_px(12), MUSE_CHARM_ON_SURFACE);
#endif
    build_battery(bar);
    tick(bar);
    lv_obj_add_event_cb(bar, on_deleted, LV_EVENT_DELETE, lv_timer_create(on_tick, TICK_MS, bar));
    return bar;
}
