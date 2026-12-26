#include "muse_status_bar.h"

#include <stdio.h>
#include <string.h>

#include "muse_battery.h"
#include "muse_ble.h"
#include "muse_chat.h"
#include "muse_home.h"
#include "muse_motion.h"
#include "muse_passcode.h"
#include "muse_recorder.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_vol_show.h"
#include "muse_charm_ui.h"
#include "muse_wifi.h"
#if CONFIG_MUSE_CHARM_TAILNET
#include "muse_tailnet.h"
#endif

#define GAP 6              /* dp between the icons' ink */
#define CLOCK_GAP 8        /* dp kept clear beside the clock */
#define OFF_OPA LV_OPA_30  /* a link that's down: its icon dim, as iOS's empty Wi-Fi arcs */
#define BATTERY_W 28       /* dp: iOS's battery, the number inside. "100" and the bolt fit, so it's never wider */
#define BATTERY_H 13
#define NUB_W 1              /* dp: its nub's width, and the gap before it */
#define EMPTY 0x8e8e93     /* its empty part: iOS's gray, the black number clear on it and on every fill */
#define BATTERY_LOW 20     /* %: on battery, the fill turns red at or under it */
#define RED 0xff453a       /* iOS's */
#define YELLOW 0xffd60a    /* the fill with Battery Saver, and the bolt: iOS's yellow */
#define BOLT_EDGE 2        /* px: black around the bolt, for yellow alone hardly shows on the green */
#define TICK_MS 1000
#define JOIN_MS 300          /* while Wi-Fi joins, each arc's turn */

/* The bar's children, from the right, and on in a second row when the first is full. */
enum { PLUG, BATTERY, WIFI, BLE,
#if CONFIG_MUSE_CHARM_TAILNET
       TAILNET,
#endif
       MUSE, GUEST, RECORDS, MUTED };

/* The label only as wide as the glyph's ink, so the gaps between icons look even. */
static void trim(lv_obj_t *label, const char *glyph)
{
    lv_font_glyph_dsc_t g;
    uint32_t letter = (glyph[0] & 0x0f) << 12 | (glyph[1] & 0x3f) << 6 | (glyph[2] & 0x3f);   /* icons are 3 bytes long */
    if (!lv_font_get_glyph_dsc(muse_charm_status_font(), &g, letter, 0)) return;
    lv_obj_set_width(label, g.box_w);
    lv_obj_set_style_pad_left(label, -g.ofs_x, 0);
    lv_obj_set_style_pad_right(label, g.ofs_x + g.box_w - g.adv_w, 0);
}

static lv_obj_t *icon(lv_obj_t *bar, const char *glyph)
{
    lv_obj_t *l = lv_label_create(bar);
    lv_obj_set_style_text_font(l, muse_charm_status_font(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(MUSE_CHARM_ON_SURFACE), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(l, glyph);
    trim(l, glyph);
    return l;
}

static void shown(lv_obj_t *obj, bool show)
{
    if (show == lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !show);
    }
}

/* The battery's parts. The fill is as large as the body, and the level shows only its left part. */
enum { BODY, LEVEL, TEXT, NUB };   /* TEXT: the number, then the bolt */

static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(obj, muse_charm_px(w), muse_charm_px(h));
    lv_obj_set_style_radius(obj, muse_charm_px(radius), 0);
    lv_obj_set_style_bg_opa(obj, radius ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    return obj;
}

static void on_bolt_draw(lv_event_t *e)
{
    static const lv_point_t AROUND[] = { {2, 0}, {-2, 0}, {0, 2}, {0, -2}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1} };
    lv_obj_t *bolt = lv_event_get_current_target(e);
    if (lv_event_get_code(e) == LV_EVENT_REFR_EXT_DRAW_SIZE) {
        lv_event_set_ext_draw_size(e, BOLT_EDGE);
        return;
    }
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    lv_obj_init_draw_label_dsc(bolt, LV_PART_MAIN, &dsc);
    dsc.text = MUSE_CHARM_ICON_BOLT;
    dsc.color = lv_color_black();
    lv_area_t at;
    lv_obj_get_coords(bolt, &at);
    for (size_t i = 0; i < sizeof(AROUND) / sizeof(AROUND[0]); i++) {
        lv_area_t a = at;
        lv_area_move(&a, AROUND[i].x, AROUND[i].y);
        lv_draw_label(lv_event_get_layer(e), &dsc, &a);
    }
}

static lv_obj_t *battery_label(lv_obj_t *parent, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, muse_charm_battery_font(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

static void build_battery(lv_obj_t *bar)
{
    lv_obj_t *battery = box(bar, BATTERY_W + 2 * NUB_W, BATTERY_H, 0);
    lv_obj_set_style_bg_color(box(battery, BATTERY_W, BATTERY_H, 4), lv_color_hex(EMPTY), 0);
    box(box(battery, BATTERY_W, BATTERY_H, 0), BATTERY_W, BATTERY_H, 4);
    lv_obj_t *text = box(battery, BATTERY_W, BATTERY_H, 0);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(text, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(text, BOLT_EDGE, 0);
    battery_label(text, 0, "");
    lv_obj_t *bolt = battery_label(text, YELLOW, MUSE_CHARM_ICON_BOLT);
    lv_obj_add_event_cb(bolt, on_bolt_draw, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    lv_obj_add_event_cb(bolt, on_bolt_draw, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(bolt);
    lv_obj_align(box(battery, NUB_W, 4, NUB_W), LV_ALIGN_RIGHT_MID, 0, 0);
}

static void tick_battery(lv_obj_t *bar)
{
    lv_obj_t *battery = lv_obj_get_child(bar, BATTERY);
    muse_power_t p = muse_state_power();
    bool none = p.battery_pct < 0;
    shown(battery, !none);
    shown(lv_obj_get_child(bar, PLUG), none);
    if (none) {
        return;
    }
    int pct = p.battery_pct > 100 ? 100 : p.battery_pct;
    char text[16] = "";
    if (muse_settings_battery_percent()) {
        snprintf(text, sizeof(text), "%d", pct);
    }
    lv_obj_t *level = lv_obj_get_child(battery, LEVEL), *number = lv_obj_get_child(lv_obj_get_child(battery, TEXT), 0);
    shown(number, text[0]);
    shown(lv_obj_get_child(lv_obj_get_child(battery, TEXT), 1), p.charging);
    if (strcmp(lv_label_get_text(number), text)) {
        lv_label_set_text(number, text);
    }
    lv_color_t fill = lv_color_hex(p.charging || p.charge_done    ? MUSE_CHARM_CHARGING
                                   : muse_battery_saver()         ? YELLOW
                                   : !p.usb && pct <= BATTERY_LOW ? RED
                                                                  : MUSE_CHARM_ON_SURFACE);
    int width = muse_charm_px(BATTERY_W) * pct / 100;
    lv_obj_t *full = lv_obj_get_child(level, 0);
    if (lv_obj_get_style_width(level, 0) != width || !lv_color_eq(lv_obj_get_style_bg_color(full, 0), fill)) {
        lv_obj_set_width(level, width);
        lv_obj_set_style_bg_color(full, fill, 0);
        lv_obj_set_style_bg_color(lv_obj_get_child(battery, NUB), pct == 100 ? fill : lv_color_hex(EMPTY), 0);
    }
}

/* Returns how long until the next. */
static uint32_t tick(lv_obj_t *bar)
{
    bool joining = false;
    lv_obj_t *muted = lv_obj_get_child(bar, MUTED);
    if (muted) {
        bool speaker = muse_settings_speaker_on() && !muse_motion_quiet();   /* face down mutes too (Flip to Mute) */
        shown(muted, muse_vol_muted(speaker, muse_settings_volume()));
    }

    muse_chat_status_t chat;
    muse_chat_status(&chat);
    shown(lv_obj_get_child(bar, MUSE), chat.state == MUSE_CHAT_OFFLINE || chat.state == MUSE_CHAT_UNREACHABLE);

    shown(lv_obj_get_child(bar, GUEST), muse_passcode_guest());
    shown(lv_obj_get_child(bar, RECORDS), muse_recorder_on());

    lv_obj_t *ble_l = lv_obj_get_child(bar, BLE);
    muse_ble_status_t ble;
    muse_ble_status(&ble);
    const char *glyph = muse_passcode_trusted() ? MUSE_CHARM_ICON_PHONELINK_LOCK : MUSE_CHARM_ICON_BLUETOOTH;
    if (strcmp(lv_label_get_text(ble_l), glyph)) {
        lv_label_set_text(ble_l, glyph);
        trim(ble_l, glyph);
    }
    lv_opa_t opa = ble.state == MUSE_BLE_CONNECTED ? LV_OPA_COVER : OFF_OPA;
    if (lv_obj_get_style_text_opa(ble_l, 0) != opa) {
        lv_obj_set_style_text_opa(ble_l, opa, 0);
    }

    if (muse_home_wifi_build()) {
        muse_wifi_status_t w;
        muse_wifi_status(&w);
        joining = w.state == MUSE_WIFI_CONNECTING;
        lv_obj_t *fan = lv_obj_get_child(bar, WIFI);
        if (joining) {
            muse_charm_wifi_joining_set(fan, lv_tick_get() / JOIN_MS);
        } else {
            muse_charm_wifi_bars_set(fan, w.state == MUSE_WIFI_CONNECTED ? muse_charm_wifi_level(w.rssi)
                                          : w.state == MUSE_WIFI_OFF     ? -1
                                                                         : 0);
        }
    }
#if CONFIG_MUSE_CHARM_TAILNET
    muse_tailnet_status_t state;
    muse_tailnet_status(&state);
    lv_obj_t *mark = lv_obj_get_child(bar, TAILNET);
    shown(mark, state.enabled);
    /* Connecting, the logo and the gray dots take turns. */
    bool logo = state.ip || state.help || (state.connecting && lv_tick_get() / TICK_MS % 2);
    muse_charm_tailnet_icon_set(mark, logo, state.help ? MUSE_CHARM_ERROR : MUSE_CHARM_ON_SURFACE);
#endif
    tick_battery(bar);
    return joining ? JOIN_MS : TICK_MS;
}

static void on_tick(lv_timer_t *t)
{
    lv_timer_set_period(t, tick(lv_timer_get_user_data(t)));
}

static void on_deleted(lv_event_t *e)
{
    lv_timer_delete(lv_event_get_user_data(e));
}

lv_obj_t *muse_status_bar_microphone(lv_obj_t *parent)
{
    lv_obj_t *l = icon(parent, MUSE_CHARM_ICON_MIC);
    lv_obj_set_style_text_color(l, lv_color_hex(RED), 0);
    return l;
}

lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    int side = muse_charm_px(MUSE_CHARM_INSET_SIDE);
    lv_obj_set_size(bar, lv_display_get_horizontal_resolution(NULL) - 2 * side - muse_charm_px(CLOCK_GAP) - clock_w,
                    LV_SIZE_CONTENT);
    lv_obj_set_style_base_dir(bar, LV_BASE_DIR_RTL, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(bar, muse_charm_px(GAP), 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(bar, LV_ALIGN_TOP_RIGHT, -side, mid - lv_font_get_line_height(muse_charm_status_font()) / 2);

    icon(bar, MUSE_CHARM_ICON_POWER);   /* no battery: on USB power */
    build_battery(bar);
    lv_obj_t *wifi = muse_charm_wifi_bars(bar, muse_charm_status_font(), MUSE_CHARM_ON_SURFACE);
    lv_obj_set_flag(wifi, LV_OBJ_FLAG_HIDDEN, !muse_home_wifi_build());
    icon(bar, MUSE_CHARM_ICON_BLUETOOTH);
#if CONFIG_MUSE_CHARM_TAILNET
    muse_charm_tailnet_icon(bar, muse_charm_px(12), MUSE_CHARM_ON_SURFACE);
#endif
    lv_obj_set_style_text_color(icon(bar, MUSE_CHARM_ICON_CLOUD_OFF), lv_color_hex(MUSE_CHARM_ERROR), 0);
    icon(bar, MUSE_CHARM_ICON_PERSON);
    muse_status_bar_microphone(bar);
    if (muted) icon(bar, MUSE_CHARM_ICON_VOLUME_OFF);
    for (uint32_t i = 0; i < lv_obj_get_child_count(bar); i++) {
        lv_obj_set_style_base_dir(lv_obj_get_child(bar, i), LV_BASE_DIR_LTR, 0);   /* only the row runs from the right */
    }
    tick(bar);
    lv_obj_add_event_cb(bar, on_deleted, LV_EVENT_DELETE, lv_timer_create(on_tick, TICK_MS, bar));
    return bar;
}
