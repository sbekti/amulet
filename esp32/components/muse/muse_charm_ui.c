#include "muse_charm_ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "muse_app_view.h"
#include "muse_board.h"
#include "muse_clock.h"
#include "muse_icons.h"
#include "muse_status_bar.h"
#include "muse_type.h"
#include "muse_charm_keys.h"

#define REFERENCE_DP 240       /* the panel's short side, as a large charm */
#define TITLE_PERMILLE 73      /* a header's own margins, so its text doesn't clip: 7.3 % more */
#define EDGE 2                 /* PaddingDefaults.edgePadding: the scroll indicator's gap to the edge */
#define TIME_COLOR 0xc6c6c6    /* OnBackground at luminance 80: the time, the indicator */
#define TRACK_COLOR 0x303030   /* ... at 20: the indicator's track */
#define INDICATOR_H 50         /* ScrollIndicator: its track, on a large screen */
#define INDICATOR_W 6
#define THUMB_MIN_PERCENT 30   /* the thumb's share of the track: what's on screen, within these */
#define THUMB_MAX_PERCENT 70
#define SWITCH_W 32            /* SwitchButton's switch: its track */
#define SWITCH_H 22
#define SWITCH_BORDER 2
#define THUMB_OFF 12           /* its thumb's diameter, off and on */
#define THUMB_ON 18
#define DETAIL_GAP 8            /* AlertDialog: from its title to its text */
#define CONTROL_SPACING 6      /* a switch's or radio's gap to the labels */
#define RADIO 24               /* RadioButton's control: a 9 dp ring, 2 dp wide, a 5 dp dot */
#define RADIO_RING 9
#define RADIO_STROKE 2
#define RADIO_DOT 5
#define CONTROL_MS 150

static int short_side(void)
{
    return muse_board->width < muse_board->height ? muse_board->width : muse_board->height;
}

int muse_charm_px(int dp)
{
    return (dp * short_side() + REFERENCE_DP / 2) / REFERENCE_DP;
}

/* ---- Type (TypeScaleTokens: Roboto Flex; sizes in sp, 1 sp = 1 dp) ---- */

LV_FONT_DECLARE(muse_font_charm_title_480)
LV_FONT_DECLARE(muse_font_charm_label_480)
LV_FONT_DECLARE(muse_font_charm_secondary_480)
LV_FONT_DECLARE(muse_font_charm_time_480)
LV_FONT_DECLARE(muse_font_charm_subtitle_480)
LV_FONT_DECLARE(muse_font_charm_picker_480)
LV_FONT_DECLARE(muse_font_charm_body_480)

static const struct {
    const lv_font_t *font, *symbols;
    int line_dp;
} TEXT[] = {
    [MUSE_CHARM_TITLE] = { &muse_font_charm_title_480, &lv_font_montserrat_28, 18 },
    [MUSE_CHARM_LABEL] = { &muse_font_charm_label_480, &lv_font_montserrat_28, 18 },
    [MUSE_CHARM_SECONDARY] = { &muse_font_charm_secondary_480, &lv_font_montserrat_20, 16 },
    [MUSE_CHARM_TIME] = { &muse_font_charm_time_480, NULL, 18 },
    [MUSE_CHARM_SUBTITLE] = { &muse_font_charm_subtitle_480, &lv_font_montserrat_28, 16 },
    [MUSE_CHARM_BODY] = { &muse_font_charm_body_480, &lv_font_montserrat_20, 16 },
};

const lv_font_t *muse_charm_font(muse_charm_text_t text)
{
    static lv_font_t fonts[sizeof(TEXT) / sizeof(TEXT[0])];
    if (!fonts[text].get_glyph_dsc) {
        fonts[text] = *TEXT[text].font;
        fonts[text].fallback = TEXT[text].symbols;
    }
    return &fonts[text];
}

void muse_charm_text(lv_obj_t *label, muse_charm_text_t text)
{
    const lv_font_t *font = muse_charm_font(text);
    int space = muse_charm_px(TEXT[text].line_dp) - lv_font_get_line_height(font);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_line_space(label, space > 0 ? space : 0, 0);
    lv_obj_set_style_text_letter_space(label, 1, 0);   /* 0.4 sp */
    /* Centred on its capitals, not its line box: from the capitals' top to the last baseline, whatever the line
     * count. Text centred by line box sits high, the room under the baseline being larger than over the caps. */
    lv_obj_set_style_translate_y(label, (font->base_line - muse_type_ink_top(font, 'H')) / 2, 0);
}

lv_obj_t *muse_charm_label(lv_obj_t *parent, muse_charm_text_t type, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    muse_charm_text(l, type);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

/* ---- Icons ---- */

LV_FONT_DECLARE(muse_font_charm_icons_480)
LV_FONT_DECLARE(muse_font_charm_icons_button_480)

const lv_font_t *muse_charm_icon_font(void)
{
    return &muse_font_charm_icons_480;
}

LV_FONT_DECLARE(muse_font_charm_icons_status_480)

const lv_font_t *muse_charm_status_font(void)
{
    return &muse_font_charm_icons_status_480;
}

LV_FONT_DECLARE(muse_font_charm_battery_480)

const lv_font_t *muse_charm_battery_font(void)
{
    return &muse_font_charm_battery_480;
}

#if CONFIG_MUSE_CHARM_TAILNET
static void tailnet_icon(lv_event_t *e)
{
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target(e), &area);
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = lv_obj_get_style_text_color(lv_event_get_target(e), 0);
    bool logo = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_DISABLED);
    int size = lv_area_get_width(&area) / 4;
    dot.radius = LV_RADIUS_CIRCLE;
    for (int i = 0; i < 9; i++) {
        int x = area.x1 + size * 3 * (i % 3) / 2;
        int y = area.y1 + size * 3 * (i / 3) / 2;
        lv_area_t box = { x, y, x + size - 1, y + size - 1 };
        dot.bg_opa = logo && ((i >= 3 && i <= 5) || i == 7) ? LV_OPA_COVER : LV_OPA_40;
        lv_draw_rect(lv_event_get_layer(e), &dot, &box);
    }
}

lv_obj_t *muse_charm_tailnet_icon(lv_obj_t *parent, int size, uint32_t color)
{
    lv_obj_t *mark = lv_obj_create(parent);
    lv_obj_remove_style_all(mark);
    lv_obj_remove_flag(mark, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(mark, size, size);
    lv_obj_set_style_text_color(mark, lv_color_hex(color), 0);
    lv_obj_add_event_cb(mark, tailnet_icon, LV_EVENT_DRAW_MAIN, NULL);
    return mark;
}

void muse_charm_tailnet_icon_set(lv_obj_t *mark, bool logo, uint32_t color)
{
    if (logo == lv_obj_has_state(mark, LV_STATE_DISABLED)) {
        lv_obj_set_state(mark, LV_STATE_DISABLED, !logo);
        lv_obj_invalidate(mark);   /* no style depends on the state */
    }
    if (!lv_color_eq(lv_obj_get_style_text_color(mark, 0), lv_color_hex(color))) {
        lv_obj_set_style_text_color(mark, lv_color_hex(color), 0);
    }
}
#endif

#define WIFI_FAN_OPA LV_OPA_30   /* the bars a signal hasn't: iOS's dim arcs */

lv_obj_t *muse_charm_wifi_bars(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *fan = lv_label_create(parent);
    lv_obj_set_style_text_font(fan, font, 0);
    lv_obj_set_style_text_color(fan, lv_color_hex(color), 0);
    lv_obj_remove_flag(fan, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *bars = lv_label_create(fan);   /* the same glyph box, drawn over the fan */
    lv_obj_set_style_text_font(bars, font, 0);
    lv_obj_set_style_text_color(bars, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(bars, LV_OPA_COVER, 0);   /* text opacity inherits: never the fan's */
    lv_obj_remove_flag(bars, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(fan, "");
    lv_label_set_text(bars, "");
    muse_charm_wifi_bars_set(fan, 0);
    return fan;
}

static void set_glyph(lv_obj_t *label, const char *glyph)
{
    if (strcmp(lv_label_get_text(label), glyph)) {
        lv_label_set_text(label, glyph);
    }
}

/* lit over the dim fan, or Wi-Fi off. */
static void set_fan(lv_obj_t *fan, bool on, const char *lit)
{
    set_glyph(fan, on ? MUSE_CHARM_ICON_WIFI : MUSE_CHARM_ICON_WIFI_OFF);
    lv_opa_t opa = on ? WIFI_FAN_OPA : LV_OPA_COVER;
    if (lv_obj_get_style_text_opa(fan, 0) != opa) {
        lv_obj_set_style_text_opa(fan, opa, 0);
    }
    set_glyph(lv_obj_get_child(fan, 0), lit);
}

void muse_charm_wifi_bars_set(lv_obj_t *fan, int level)
{
    static const char *const BARS[] = { "", MUSE_CHARM_ICON_WIFI_1_BAR, MUSE_CHARM_ICON_WIFI_2_BAR, MUSE_CHARM_ICON_WIFI };
    set_fan(fan, level >= 0, BARS[level < 0 ? 0 : level > 3 ? 3 : level]);
}

void muse_charm_wifi_joining_set(lv_obj_t *fan, uint32_t step)
{
    static const char *const ARCS[] = {
        MUSE_CHARM_ICON_WIFI_ARC_1, MUSE_CHARM_ICON_WIFI_ARC_2, MUSE_CHARM_ICON_WIFI_ARC_3, MUSE_CHARM_ICON_WIFI_ARC_2
    };
    set_fan(fan, true, ARCS[step % 4]);
}

int muse_charm_wifi_level(int rssi)
{
    return rssi >= -60 ? 3 : rssi >= -70 ? 2 : 1;
}

lv_obj_t *muse_charm_icon(lv_obj_t *parent, const char *icon, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, &muse_font_charm_icons_480, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_size(l, muse_charm_px(MUSE_CHARM_ICON), muse_charm_px(MUSE_CHARM_ICON));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, icon);
    return l;
}

lv_obj_t *muse_charm_button_icon(lv_obj_t *parent, const char *icon, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, &muse_font_charm_icons_button_480, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, icon);
    lv_obj_center(l);
    return l;
}

const char *muse_charm_icon_for(int muse_icon)
{
    static const char *const ICONS[MUSE_ICON_COUNT] = {
        [MUSE_ICON_CALL] = MUSE_CHARM_ICON_CALL,
        [MUSE_ICON_CALL_END] = MUSE_CHARM_ICON_CALL_END,
        [MUSE_ICON_VOLUME_UP] = MUSE_CHARM_ICON_VOLUME_UP,
        [MUSE_ICON_VOLUME_OFF] = MUSE_CHARM_ICON_VOLUME_OFF,
        [MUSE_ICON_MIC] = MUSE_CHARM_ICON_MIC,
        [MUSE_ICON_BLUETOOTH] = MUSE_CHARM_ICON_BLUETOOTH,
        [MUSE_ICON_WIFI] = MUSE_CHARM_ICON_WIFI,
        [MUSE_ICON_POWER] = MUSE_CHARM_ICON_POWER_SETTINGS_NEW,
        [MUSE_ICON_INFO] = MUSE_CHARM_ICON_INFO,
        [MUSE_ICON_VIDEOCAM] = MUSE_CHARM_ICON_VIDEOCAM,
        [MUSE_ICON_ADD] = MUSE_CHARM_ICON_ADD,
        [MUSE_ICON_REMOVE] = MUSE_CHARM_ICON_REMOVE,
        [MUSE_ICON_DISPLAY] = MUSE_CHARM_ICON_BRIGHTNESS_6,
        [MUSE_ICON_BATTERY] = MUSE_CHARM_ICON_BATTERY_FULL,
        [MUSE_ICON_HOME] = MUSE_CHARM_ICON_HOME,
        [MUSE_ICON_DEVELOPER] = MUSE_CHARM_ICON_DEVELOPER_MODE,
        [MUSE_ICON_CHARGING] = MUSE_CHARM_ICON_BOLT,
        [MUSE_ICON_LOCK] = MUSE_CHARM_ICON_LOCK,
        [MUSE_ICON_TOUCH] = MUSE_CHARM_ICON_TOUCH_APP,
        [MUSE_ICON_BACKSPACE] = MUSE_CHARM_ICON_BACKSPACE,
    };
    return muse_icon >= 0 && muse_icon < MUSE_ICON_COUNT && ICONS[muse_icon] ? ICONS[muse_icon] : "";
}

/* ---- The list: TimeText above it, ScrollIndicator beside it ---- */

/* The time, as the home shows it; nothing until the time and time zone are known. */
static void time_tick(lv_timer_t *t)
{
    lv_obj_t *label = lv_timer_get_user_data(t);
    struct tm tm;
    char text[8] = "";
    if (muse_clock_local(&tm)) {
        int h = muse_clock_24h() ? tm.tm_hour : tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
        snprintf(text, sizeof(text), muse_clock_24h() ? "%02d:%02d" : "%d:%02d", h, tm.tm_min);
    }
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void on_time_deleted(lv_event_t *e)
{
    lv_timer_delete(lv_event_get_user_data(e));
}

#define TOP_BAND 33   /* dp: the top bar's band, the time and the status icons on its middle line */
#define TITLE_TOP 28  /* dp: a screen's title, its capitals 8 dp under the time's digits (a list's top) */
#define TITLE_GAP 12  /* dp: under the title, before the content */
#define ITEM_GAP 4    /* dp: between a list's items */
#define GROUP_GAP 16  /* dp: between its groups */

lv_obj_t *muse_charm_time(lv_obj_t *parent)
{
    lv_obj_t *l = muse_charm_label(parent, MUSE_CHARM_TIME, TIME_COLOR, "");
    lv_obj_set_style_min_height(l, lv_font_get_line_height(muse_charm_font(MUSE_CHARM_TIME)), 0);
    lv_timer_t *t = lv_timer_create(time_tick, 1000, l);
    time_tick(t);
    lv_obj_add_event_cb(l, on_time_deleted, LV_EVENT_DELETE, t);
    return l;
}

static void on_list_scroll(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_current_target(e);
    lv_obj_t *track = lv_event_get_user_data(e);
    int top = lv_obj_get_scroll_top(list), range = top + lv_obj_get_scroll_bottom(list);
    if (range <= 0) {
        lv_obj_add_flag(track, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int view = lv_obj_get_height(list), track_h = lv_obj_get_height(track);
    int percent = view * 100 / (view + range);
    percent = percent < THUMB_MIN_PERCENT ? THUMB_MIN_PERCENT : percent > THUMB_MAX_PERCENT ? THUMB_MAX_PERCENT : percent;
    int thumb_h = track_h * percent / 100;
    int y = (track_h - thumb_h) * (top < 0 ? 0 : top > range ? range : top) / range;
    lv_obj_t *thumb = lv_obj_get_child(track, 0);
    lv_obj_set_height(thumb, thumb_h);
    lv_obj_set_y(thumb, y);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_HIDDEN);
}

static void on_list_deleted(lv_event_t *e)
{
    lv_obj_delete(lv_event_get_user_data(e));
}

/* The list's track, or NULL. */
static lv_obj_t *indicator_of(lv_obj_t *list)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(list); i++) {
        lv_event_dsc_t *event = lv_obj_get_event_dsc(list, i);
        if (lv_event_dsc_get_cb(event) == on_list_deleted) {
            return lv_event_dsc_get_user_data(event);
        }
    }
    return NULL;
}

bool muse_charm_has_scroll_indicator(lv_obj_t *list)
{
    return indicator_of(list) != NULL;
}

void muse_charm_scroll_indicator(lv_obj_t *list, bool on)
{
    lv_obj_t *track = indicator_of(list);
    if (on == (track != NULL)) {
        return;
    }
    if (!on) {
        lv_obj_remove_event_cb(list, on_list_scroll);
        lv_obj_remove_event_cb(list, on_list_deleted);
        lv_obj_delete(track);
        return;
    }
    track = lv_obj_create(lv_obj_get_parent(list));
    lv_obj_remove_style_all(track);
    lv_obj_set_size(track, muse_charm_px(INDICATOR_W), muse_charm_px(INDICATOR_H));
    lv_obj_align(track, LV_ALIGN_RIGHT_MID, -muse_charm_px(EDGE), 0);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(track, lv_color_hex(TRACK_COLOR), 0);
    lv_obj_add_flag(track, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *thumb = lv_obj_create(track);
    lv_obj_remove_style_all(thumb);
    lv_obj_set_width(thumb, lv_pct(100));
    lv_obj_set_style_radius(thumb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(thumb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(thumb, lv_color_hex(TIME_COLOR), 0);
    lv_obj_remove_flag(thumb, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(list, on_list_scroll, LV_EVENT_SCROLL, track);
    lv_obj_add_event_cb(list, on_list_scroll, LV_EVENT_LAYOUT_CHANGED, track);
    lv_obj_add_event_cb(list, on_list_deleted, LV_EVENT_DELETE, track);
}

int muse_charm_top_bar_mid(void)
{
    return muse_charm_px(TOP_BAND) / 2;
}

void muse_charm_top_bar(lv_obj_t *parent)
{
    int mid = muse_charm_top_bar_mid();
    lv_obj_t *time = muse_charm_time(parent);
    lv_obj_align(time, LV_ALIGN_TOP_LEFT, muse_charm_px(MUSE_CHARM_INSET_SIDE),
                 mid - lv_font_get_line_height(muse_charm_font(MUSE_CHARM_TIME)) / 2);
    lv_obj_add_flag(time, LV_OBJ_FLAG_FLOATING);
    lv_point_t room;
    lv_text_get_size(&room, "00:00", muse_charm_font(MUSE_CHARM_TIME), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_add_flag(muse_status_bar_create(parent, mid, room.x, true), LV_OBJ_FLAG_FLOATING);
}

int muse_charm_list_width(void)
{
    return muse_charm_px(216);   /* Wear's side margins, 5.2 %, on even pixels */
}

lv_obj_t *muse_charm_column(lv_obj_t *parent)
{
    lv_obj_t *list = lv_obj_create(parent);
    lv_obj_remove_style_all(list);
    int gap = muse_charm_px(ITEM_GAP);
    int top = muse_charm_px(TITLE_TOP);   /* its header first */
    int width = muse_charm_list_width();
    int margin = (muse_board->width - width) / 2;
    lv_obj_set_size(list, width, muse_board->height - top);
    lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_ext_click_area(list, margin > top ? margin : top);   /* drags can start outside the column */
    lv_obj_set_style_pad_row(list, gap, 0);
    lv_obj_set_style_pad_bottom(list, muse_board->height / 4, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    return list;
}

lv_obj_t *muse_charm_list(lv_obj_t *parent)
{
    lv_obj_t *list = muse_charm_column(parent);
    muse_charm_top_bar(parent);
    muse_charm_scroll_indicator(list, true);
    muse_charm_scroll_picture(list);
    return list;
}

lv_obj_t *muse_charm_title(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = muse_charm_label(parent, MUSE_CHARM_TITLE, MUSE_CHARM_ON_BACKGROUND, text);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, muse_charm_px(TITLE_TOP));
    return l;
}

int muse_charm_content_top(void)
{
    return muse_charm_px(TITLE_TOP) + lv_font_get_line_height(muse_charm_font(MUSE_CHARM_TITLE)) +
           muse_charm_px(TITLE_GAP + ITEM_GAP);
}

lv_obj_t *muse_charm_header(lv_obj_t *list, const char *title)
{
    lv_obj_t *h = lv_obj_create(list);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_bottom(h, muse_charm_px(TITLE_GAP), 0);   /* the time above it is the list's own top margin */
    lv_obj_set_style_pad_hor(h, short_side() * TITLE_PERMILLE / 1000, 0);
    lv_obj_set_style_pad_row(h, muse_charm_px(DETAIL_GAP), 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = muse_charm_label(h, MUSE_CHARM_TITLE, MUSE_CHARM_ON_BACKGROUND, title);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return h;
}

lv_obj_t *muse_charm_subheader(lv_obj_t *list)
{
    lv_obj_t *h = lv_obj_create(list);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(h, muse_charm_px(16), 0);
    lv_obj_set_style_pad_bottom(h, muse_charm_px(8), 0);
    lv_obj_set_style_pad_hor(h, muse_charm_px(14), 0);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return h;
}

void muse_charm_group(lv_obj_t *item)
{
    lv_obj_set_style_margin_top(item, muse_charm_px(GROUP_GAP - ITEM_GAP), 0);
}

void muse_charm_fill(lv_obj_t *button, bool primary)
{
    lv_color_t color = lv_color_hex(MUSE_CHARM_PRIMARY);
    lv_obj_set_style_bg_color(button, primary ? color : lv_color_hex(MUSE_CHARM_SURFACE), 0);
    lv_obj_set_style_bg_color(button, primary ? lv_color_darken(color, LV_OPA_20) : lv_color_hex(MUSE_CHARM_SURFACE_HIGH),
                              LV_STATE_PRESSED);
}

/* By its own color: the one it shows is another while it's pressed. */
static bool is_primary(lv_obj_t *button)
{
    lv_style_value_t own;
    return lv_obj_get_local_style_prop(button, LV_STYLE_BG_COLOR, &own, 0) == LV_STYLE_RES_FOUND &&
           lv_color_eq(own.color, lv_color_hex(MUSE_CHARM_PRIMARY));
}

/* ---- IconToggleButton ---- */

lv_obj_t *muse_charm_icon_toggle(lv_obj_t *parent, const char *icon)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, muse_charm_px(MUSE_CHARM_ICON_TOGGLE), muse_charm_px(MUSE_CHARM_ICON_TOGGLE));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(muse_charm_icon(b, icon, 0));
    muse_charm_fill(b, true);
    muse_charm_icon_toggle_set(b, icon, false);
    return b;
}

void muse_charm_icon_toggle_set(lv_obj_t *button, const char *icon, bool on)
{
    lv_obj_t *l = lv_obj_get_child(button, 0);
    if (strcmp(lv_label_get_text(l), icon)) {
        lv_label_set_text(l, icon);
    }
    if (on == is_primary(button)) {
        return;
    }
    muse_charm_fill(button, on);
    lv_obj_set_style_text_color(l, lv_color_hex(on ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE_VARIANT), 0);
}

/* ---- Button, SwitchButton, RadioButton ---- */

/* DisabledContainerOpacity and DisabledContentOpacity (0.12, 0.38) of OnSurface, over black: the nearest greys RGB565
 * shows without a green tint. */
#define DISABLED_CONTAINER 0x212021
#define DISABLED_CONTENT 0x736973

/* 52 dp, or taller when its labels wrap. LVGL tops the row of a content-sized flex row, so the
 * height is set here, after layout, rather than left to LV_SIZE_CONTENT and a minimum. */
static void on_button_layout(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_current_target(e);
    /* What it holds: its tallest child in a row, or in a column (a label over its value) all of them. */
    bool column = lv_obj_get_style_flex_flow(b, 0) == LV_FLEX_FLOW_COLUMN;
    uint32_t n = lv_obj_get_child_count(b);
    int content = column && n > 1 ? (int)(n - 1) * lv_obj_get_style_pad_row(b, 0) : 0;
    for (uint32_t i = 0; i < n; i++) {
        int h = lv_obj_get_height(lv_obj_get_child(b, i));
        content = column ? content + h : h > content ? h : content;
    }
    int need = content + lv_obj_get_style_pad_top(b, 0) + lv_obj_get_style_pad_bottom(b, 0);
    int least = muse_charm_px((int)(intptr_t)lv_event_get_user_data(e));
    int h = need > least ? need : least;
    if (lv_obj_get_height(b) != h) {
        lv_obj_set_height(b, h);
    }
}

static lv_obj_t *button(lv_obj_t *parent, int height_dp)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, lv_pct(100), muse_charm_px(height_dp));
    lv_obj_add_event_cb(b, on_button_layout, LV_EVENT_LAYOUT_CHANGED, (void *)(intptr_t)height_dp);
    lv_obj_set_style_radius(b, muse_charm_px(26), 0);   /* CornerLarge: a pill at one line */
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    muse_charm_fill(b, false);
    lv_obj_set_style_bg_color(b, lv_color_hex(MUSE_CHARM_PRIMARY_CONTAINER), LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(b, lv_color_hex(DISABLED_CONTAINER), LV_STATE_DISABLED);
    lv_obj_set_style_pad_column(b, muse_charm_px(MUSE_CHARM_ICON_SPACING), 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}

lv_obj_t *muse_charm_button(lv_obj_t *list, int icon_dp)
{
    lv_obj_t *b = button(list, MUSE_CHARM_BUTTON_H);
    lv_obj_set_style_pad_left(b, muse_charm_px(icon_dp >= MUSE_CHARM_ICON_LARGE ? 12 : 14), 0);
    lv_obj_set_style_pad_right(b, muse_charm_px(14), 0);
    lv_obj_set_style_pad_ver(b, muse_charm_px(6), 0);
    return b;
}

lv_obj_t *muse_charm_compact_button(lv_obj_t *parent, const char *icon, const char *text)
{
    lv_obj_t *b = button(parent, MUSE_CHARM_COMPACT_H);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(b, muse_charm_px(12), 0);
    lv_obj_set_ext_click_area(b, muse_charm_px((48 - MUSE_CHARM_COMPACT_H) / 2));
    if (icon) {
        muse_charm_icon(b, icon, MUSE_CHARM_ON_SURFACE);
    }
    muse_charm_label(b, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, text);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -muse_charm_px(6));
    return b;
}

lv_obj_t *muse_charm_text_button(lv_obj_t *list, const char *icon, const char *text, uint32_t color)
{
    lv_obj_t *b = muse_charm_button(list, icon ? MUSE_CHARM_ICON : 0);
    if (icon) {
        muse_charm_icon(b, icon, color);
    }
    lv_obj_t *l = muse_charm_label(b, MUSE_CHARM_LABEL, color, text);
    lv_obj_set_flex_grow(l, 1);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    if (!icon) {
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);   /* Wear's Button: a label alone is centred */
    }
    return b;
}

#define HOLD_MS 3000
#define HOLD_TEXT "Hold to Erase (3 s)"

static void on_hold(lv_event_t *e)
{
    static uint32_t start;
    static bool holding;   /* and not done yet */
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *label = lv_obj_get_child(lv_event_get_current_target(e), -1);
    void (*held)(void) = lv_event_get_user_data(e);
    if (code == LV_EVENT_PRESSED) {
        start = lv_tick_get();
        holding = true;
    }
    if (!holding) return;
    uint32_t ms = lv_tick_elaps(start);
    bool scrolls = code == LV_EVENT_PRESSING && lv_indev_get_scroll_obj(lv_indev_active());
    if (scrolls || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_RELEASED) {
        holding = false;
        lv_label_set_text(label, HOLD_TEXT);
    } else if (code == LV_EVENT_PRESSING && ms < HOLD_MS) {
        char text[24];
        snprintf(text, sizeof(text), "Keep holding (%u)", (unsigned)((HOLD_MS - ms + 999) / 1000));
        if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
    } else if (code == LV_EVENT_PRESSING) {
        holding = false;
        lv_label_set_text(label, HOLD_TEXT);
        held();   /* the button may be gone after this */
    }
}

lv_obj_t *muse_charm_hold_button(lv_obj_t *list, void (*held)(void))
{
    lv_obj_t *b = muse_charm_text_button(list, NULL, HOLD_TEXT, MUSE_CHARM_ERROR);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_PRESS_LOCK);   /* a finger that slides off lets go */
    lv_obj_add_event_cb(b, on_hold, LV_EVENT_ALL, held);
    return b;
}

/* label: the first label's color, or its icon's. */
static void color_labels(lv_obj_t *parent, uint32_t label, uint32_t secondary)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); i++) {
        lv_obj_t *child = lv_obj_get_child(parent, i);
        if (!lv_obj_check_type(child, &lv_label_class)) {
            color_labels(child, label, secondary);
        } else {
            lv_obj_set_style_text_color(child, lv_color_hex(i == 0 ? label : secondary), 0);
        }
    }
}

void muse_charm_button_enable(lv_obj_t *button, bool enabled)
{
    if (enabled != lv_obj_has_state(button, LV_STATE_DISABLED)) {
        return;
    }
    lv_obj_set_state(button, LV_STATE_DISABLED, !enabled);
    if (!enabled) {
        color_labels(button, DISABLED_CONTENT, DISABLED_CONTENT);
    } else if (is_primary(button)) {
        color_labels(button, MUSE_CHARM_ON_PRIMARY, MUSE_CHARM_ON_PRIMARY);
    } else {
        color_labels(button, MUSE_CHARM_ON_SURFACE, MUSE_CHARM_ON_SURFACE_VARIANT);
    }
}

void muse_charm_main_button(lv_obj_t *button, bool main)
{
    if (main == is_primary(button)) {
        return;
    }
    muse_charm_fill(button, main);
    uint32_t content = main ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE;
    color_labels(button, content, content);
}

/* A switch's or radio's gap to the labels before it (the button's column gap is the icon's). */
static void control_gap(lv_obj_t *control)
{
    lv_obj_set_style_margin_left(control, muse_charm_px(CONTROL_SPACING) - muse_charm_px(MUSE_CHARM_ICON_SPACING), 0);
}

static void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t color, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.opa = opa;
    d.width = muse_charm_px(2);
    d.round_start = d.round_end = 1;
    d.p1 = (lv_point_precise_t){ x1, y1 };
    d.p2 = (lv_point_precise_t){ x2, y2 };
    lv_draw_line(layer, &d);
}

/* The thumb's check mark, in the switch's Primary, while it's on. */
static void on_switch_draw(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    if (!lv_obj_has_state(sw, LV_STATE_CHECKED)) {
        return;
    }
    lv_area_t a;
    lv_obj_get_coords(sw, &a);
    int r = muse_charm_px(4);   /* the mark's half width, inside the 9 dp thumb */
    int cx = a.x2 - lv_area_get_height(&a) / 2, cy = (a.y1 + a.y2) / 2;
    line(lv_event_get_layer(e), cx - r, cy, cx - r / 3, cy + r * 2 / 3, MUSE_CHARM_PRIMARY, LV_OPA_COVER);
    line(lv_event_get_layer(e), cx - r / 3, cy + r * 2 / 3, cx + r, cy - r * 2 / 3, MUSE_CHARM_PRIMARY, LV_OPA_COVER);
}

static void on_button_click(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_user_data(e);
    lv_obj_set_state(sw, LV_STATE_CHECKED, !lv_obj_has_state(sw, LV_STATE_CHECKED));
    lv_obj_send_event(sw, LV_EVENT_VALUE_CHANGED, NULL);
}

/* However the switch turns (a tap, or the code setting it), its button follows. */
static void on_switch_state(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    lv_obj_set_state(lv_event_get_user_data(e), LV_STATE_CHECKED, lv_obj_has_state(sw, LV_STATE_CHECKED));
}

void muse_charm_switch_look(lv_obj_t *sw)
{
    int h = muse_charm_px(SWITCH_H);
    lv_obj_remove_style_all(sw);
    lv_obj_set_size(sw, muse_charm_px(SWITCH_W), h);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(MUSE_CHARM_SURFACE), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(MUSE_CHARM_PRIMARY), LV_STATE_CHECKED);
    lv_obj_set_style_border_width(sw, muse_charm_px(SWITCH_BORDER), 0);
    lv_obj_set_style_border_color(sw, lv_color_hex(MUSE_CHARM_OUTLINE), 0);
    lv_obj_set_style_border_color(sw, lv_color_hex(MUSE_CHARM_PRIMARY), LV_STATE_CHECKED);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(MUSE_CHARM_OUTLINE), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(MUSE_CHARM_PRIMARY_CONTAINER), LV_PART_KNOB | LV_STATE_CHECKED);
    /* The knob is a square the switch's height, grown by its padding: shrunk here to the thumb. */
    lv_obj_set_style_pad_all(sw, -(h - muse_charm_px(THUMB_OFF)) / 2, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -(h - muse_charm_px(THUMB_ON)) / 2, LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_anim_duration(sw, CONTROL_MS, 0);
    lv_obj_add_event_cb(sw, on_switch_draw, LV_EVENT_DRAW_MAIN_END, NULL);
}

void muse_charm_switch(lv_obj_t *button, lv_obj_t *sw)
{
    muse_charm_switch_look(sw);
    control_gap(sw);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);   /* the button is the control */
    lv_obj_add_event_cb(sw, on_switch_state, LV_EVENT_STATE_CHANGED, button);
    lv_obj_add_event_cb(button, on_button_click, LV_EVENT_CLICKED, sw);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_state(button, LV_STATE_CHECKED, lv_obj_has_state(sw, LV_STATE_CHECKED));
}

/* The ring, and the dot while selected: Primary when selected, Outline when not. */
static void on_radio_draw(lv_event_t *e)
{
    lv_obj_t *radio = lv_event_get_current_target(e);
    bool on = lv_obj_has_state(radio, LV_STATE_CHECKED);
    lv_area_t a;
    lv_obj_get_coords(radio, &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.color = lv_color_hex(on ? MUSE_CHARM_PRIMARY : MUSE_CHARM_OUTLINE);
    ring.width = muse_charm_px(RADIO_STROKE);
    ring.center = (lv_point_t){ cx, cy };
    ring.radius = muse_charm_px(RADIO_RING) + muse_charm_px(RADIO_STROKE) / 2;   /* the stroke's middle on 9 dp */
    ring.start_angle = 0;
    ring.end_angle = 360;
    lv_draw_arc(lv_event_get_layer(e), &ring);
    if (on) {
        int r = muse_charm_px(RADIO_DOT);
        lv_area_t dot = { cx - r, cy - r, cx + r - 1, cy + r - 1 };
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = lv_color_hex(MUSE_CHARM_PRIMARY);
        d.radius = LV_RADIUS_CIRCLE;
        lv_draw_rect(lv_event_get_layer(e), &d, &dot);
    }
}

lv_obj_t *muse_charm_radio(lv_obj_t *button)
{
    lv_obj_t *radio = lv_obj_create(button);
    lv_obj_remove_style_all(radio);
    lv_obj_set_size(radio, muse_charm_px(RADIO), muse_charm_px(RADIO));
    control_gap(radio);
    lv_obj_remove_flag(radio, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(radio, on_radio_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    return radio;
}

void muse_charm_radio_set(lv_obj_t *radio, bool selected)
{
    lv_obj_set_state(radio, LV_STATE_CHECKED, selected);
    lv_obj_set_state(lv_obj_get_parent(radio), LV_STATE_CHECKED, selected);
    lv_obj_invalidate(radio);
}

/* ---- Slider (Wear's Slider: its control size, the bar's heights and separators) ---- */

#define CONTROL 48            /* each of - and +, inside the 52 dp pill */
#define BAR_SELECTED 12
#define BAR_UNSELECTED 4
#define SEPARATOR_R 2
#define SEGMENT_PADDING 4
#define MAX_SEGMENTS 8
#define ICON_LENGTH 14        /* Material's remove and add: 14 dp strokes, 2 dp wide */

static void fill(lv_layer_t *layer, const lv_area_t *a, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    d.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(layer, &d, a);
}

static int slider_steps(lv_obj_t *bar)
{
    return (int)(intptr_t)lv_obj_get_user_data(bar);
}

/* Drawn here rather than by lv_bar: the selected part is taller than the rest. */
static void on_bar_draw(lv_event_t *e)
{
    lv_obj_t *bar = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(bar, &a);
    int w = lv_area_get_width(&a), cy = (a.y1 + a.y2) / 2;
    int lo = lv_slider_get_min_value(bar), hi = lv_slider_get_max_value(bar), v = lv_slider_get_value(bar);
    float ratio = hi > lo ? (float)(v - lo) / (float)(hi - lo) : 0;
    int segments = slider_steps(bar), r = muse_charm_px(SEPARATOR_R);
    bool segmented = segments <= MAX_SEGMENTS;
    int selected = segmented && ratio > 0 ? (int)((w + 2 * r) * ratio) + muse_charm_px(SEGMENT_PADDING) : (int)(w * ratio);
    selected = selected > w ? w : selected;

    int h = muse_charm_px(BAR_UNSELECTED);
    lv_area_t rest = { a.x1 + selected, cy - h / 2, a.x2, cy - h / 2 + h - 1 };
    if (rest.x1 <= rest.x2) {
        fill(layer, &rest, MUSE_CHARM_BACKGROUND, LV_OPA_30);
    }
    h = muse_charm_px(BAR_SELECTED);
    lv_area_t done = { a.x1, cy - h / 2, a.x1 + selected - 1, cy - h / 2 + h - 1 };
    if (selected > 0) {
        fill(layer, &done, MUSE_CHARM_PRIMARY, LV_OPA_COVER);
    }
    for (int i = 1; segmented && i < segments; i++) {
        int x = a.x1 + i * (w + 2 * r) / segments - r;
        bool on = (float)i / (float)segments <= ratio;
        lv_area_t dot = { x - r, cy - r, x + r - 1, cy + r - 1 };
        fill(layer, &dot, on ? MUSE_CHARM_PRIMARY_CONTAINER : MUSE_CHARM_PRIMARY, on ? LV_OPA_COVER : LV_OPA_50);
    }
}

static bool is_plus(lv_obj_t *control)
{
    return lv_obj_get_index(control) > 0;   /* - is first, then the bar, then + */
}

/* - or +, dimmed at its end of the range (Wear's disabled content: 38 %). */
static void on_control_draw(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_obj_t *bar = lv_obj_get_user_data(c);
    int v = lv_slider_get_value(bar);
    bool enabled = is_plus(c) ? v < lv_slider_get_max_value(bar) : v > lv_slider_get_min_value(bar);
    lv_opa_t opa = enabled ? LV_OPA_COVER : LV_OPA_40;
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2, half = muse_charm_px(ICON_LENGTH) / 2;
    line(lv_event_get_layer(e), cx - half, cy, cx + half, cy, MUSE_CHARM_ON_SURFACE, opa);
    if (is_plus(c)) {
        line(lv_event_get_layer(e), cx, cy - half, cx, cy + half, MUSE_CHARM_ON_SURFACE, opa);
    }
}

static void on_control_click(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_obj_t *bar = lv_obj_get_user_data(c);
    int lo = lv_slider_get_min_value(bar), hi = lv_slider_get_max_value(bar);
    int step = (hi - lo) / slider_steps(bar);
    int v = lv_slider_get_value(bar) + (is_plus(c) ? step : -step);
    v = v < lo ? lo : v > hi ? hi : v;
    if (v == lv_slider_get_value(bar)) {
        return;
    }
    lv_slider_set_value(bar, v, LV_ANIM_OFF);
    /* Not RELEASED: lv_slider would move the value to where this finger is. */
    lv_obj_send_event(bar, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_send_event(bar, LV_EVENT_READY, NULL);
}

/* - and + dim at the ends, however the value moves. */
static void on_bar_value(lv_event_t *e)
{
    lv_obj_invalidate(lv_obj_get_parent(lv_event_get_current_target(e)));
}

static lv_obj_t *control(lv_obj_t *pill, lv_obj_t *bar)
{
    lv_obj_t *c = lv_obj_create(pill);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, muse_charm_px(CONTROL), muse_charm_px(CONTROL));
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(MUSE_CHARM_SURFACE_HIGH), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(c, bar);
    lv_obj_add_event_cb(c, on_control_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(c, on_control_click, LV_EVENT_CLICKED, NULL);
    return c;
}

lv_obj_t *muse_charm_slider(lv_obj_t *list, int lo, int hi, int value, int steps)
{
    lv_obj_t *pill = muse_charm_button(list, 0);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE);   /* - and + are the controls */
    lv_obj_set_style_pad_hor(pill, (muse_charm_px(MUSE_CHARM_BUTTON_H) - muse_charm_px(CONTROL)) / 2, 0);
    lv_obj_set_style_pad_ver(pill, 0, 0);
    lv_obj_set_style_pad_column(pill, 0, 0);

    lv_obj_t *bar = lv_slider_create(pill);
    lv_obj_remove_style_all(bar);   /* drawn in on_bar_draw */
    lv_slider_set_range(bar, lo, hi);
    lv_slider_set_value(bar, value, LV_ANIM_OFF);
    lv_obj_set_user_data(bar, (void *)(intptr_t)(steps > 0 ? steps : 1));
    lv_obj_set_height(bar, muse_charm_px(CONTROL));   /* a finger's height to drag; the bar is drawn in its middle */
    lv_obj_set_flex_grow(bar, 1);
    lv_obj_set_ext_click_area(bar, 0);   /* - and + keep their own taps */
    lv_obj_add_event_cb(bar, on_bar_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(bar, on_bar_value, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_move_to_index(control(pill, bar), 0);
    control(pill, bar);
    return bar;
}

/* ---- Keyboard ---- */

/* As on a phone (Android's KeyboardState.java): a tap of shift is for the next character, two are caps lock, which lasts
 * through the symbols, and a space after a symbol goes back to the letters. One keyboard shows at a time. */
#define DOUBLE_TAP_MS 400   /* from one release to the next */
static bool s_caps_lock, s_symbol_typed;
static uint32_t s_shift_at;

void muse_charm_keyboard_start(lv_obj_t *kb, lv_keyboard_mode_t page)
{
    s_caps_lock = s_symbol_typed = false;
    lv_keyboard_set_mode(kb, page);
}

static void letters(lv_obj_t *kb)
{
    lv_keyboard_set_mode(kb, s_caps_lock ? LV_KEYBOARD_MODE_TEXT_UPPER : LV_KEYBOARD_MODE_TEXT_LOWER);
}

static void on_key(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_current_target(e);
    const char *key = lv_buttonmatrix_get_button_text(kb, lv_buttonmatrix_get_selected_button(kb));
    lv_keyboard_mode_t page = lv_keyboard_get_mode(kb);
    lv_keyboard_def_event_cb(e);   /* types it, or changes the page */
    if (!key || !strcmp(key, LV_SYMBOL_OK)) {
        return;
    }
    if (!strcmp(key, LV_SYMBOL_BACKSPACE)) {
        s_shift_at = lv_tick_get() - DOUBLE_TAP_MS;   /* shift again is a first tap */
    } else if (!strcmp(key, "1#")) {
        s_symbol_typed = false;
    } else if (!strcmp(key, "ABC")) {
        s_caps_lock = false;
        s_shift_at = lv_tick_get();
    } else if (!strcmp(key, "abc")) {
        if (page == LV_KEYBOARD_MODE_TEXT_UPPER) {
            s_caps_lock = !s_caps_lock && lv_tick_elaps(s_shift_at) < DOUBLE_TAP_MS;
        }
        letters(kb);
    } else if (page == LV_KEYBOARD_MODE_SPECIAL && *key != ' ') {
        s_symbol_typed = true;
    } else if (page == LV_KEYBOARD_MODE_SPECIAL ? s_symbol_typed : page == LV_KEYBOARD_MODE_TEXT_UPPER && !s_caps_lock) {
        letters(kb);
    }
}

/* The Material icon a key shows, in place of the text LVGL's keyboard knows it by, or NULL for its text. */
static const char *key_icon(lv_obj_t *kb, const char *key)
{
    if (!strcmp(key, LV_SYMBOL_OK)) {
        return MUSE_CHARM_ICON_CHECK;
    }
    if (!strcmp(key, LV_SYMBOL_BACKSPACE)) {
        return MUSE_CHARM_ICON_BACKSPACE;
    }
    bool shift = !strcmp(key, "ABC") || (!strcmp(key, "abc") && lv_keyboard_get_mode(kb) == LV_KEYBOARD_MODE_TEXT_UPPER);
    return shift ? MUSE_CHARM_ICON_KEYBOARD_CAPSLOCK : NULL;
}

/* Draws those icons; done is in Primary, and so is caps lock while it's on. Shift for one character shows in the letters. */
static void on_key_draw(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_current_target(e);
    lv_draw_task_t *task = lv_event_get_draw_task(e);
    const lv_draw_dsc_base_t *base = lv_draw_task_get_draw_dsc(task);
    if (base->part != LV_PART_ITEMS) {
        return;
    }
    const char *key = lv_buttonmatrix_get_button_text(kb, base->id1);
    const char *glyph = key_icon(kb, key);
    if (!glyph) {
        return;
    }
    lv_draw_label_dsc_t *text = lv_draw_task_get_label_dsc(task);
    if (text) {
        text->opa = LV_OPA_TRANSP;
        return;
    }
    lv_draw_fill_dsc_t *fill = lv_draw_task_get_fill_dsc(task);
    if (!fill) {
        return;
    }
    bool pressed = lv_color_eq(fill->color, lv_color_hex(MUSE_CHARM_PRIMARY));
    bool on = !strcmp(key, LV_SYMBOL_OK) || (!strcmp(key, "abc") && s_caps_lock);
    if (on) {
        fill->color = lv_color_hex(pressed ? MUSE_CHARM_PRIMARY_DIM : MUSE_CHARM_PRIMARY);
    }
    lv_draw_label_dsc_t icon;
    lv_draw_label_dsc_init(&icon);
    icon.font = &muse_font_charm_icons_480;
    icon.text = glyph;
    icon.color = lv_color_hex(on || pressed ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE);
    icon.align = LV_TEXT_ALIGN_CENTER;
    lv_area_t a;
    lv_draw_task_get_area(task, &a);
    a.y1 += (lv_area_get_height(&a) - lv_font_get_line_height(icon.font)) / 2;
    lv_draw_label(base->layer, &icon, &a);
}

lv_obj_t *muse_charm_keyboard(lv_obj_t *parent)
{
    lv_obj_t *kb = lv_keyboard_create(parent);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, MUSE_CHARM_KEYS_LOWER, MUSE_CHARM_KEYS_LETTERS_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, MUSE_CHARM_KEYS_UPPER, MUSE_CHARM_KEYS_LETTERS_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, MUSE_CHARM_KEYS_SYMBOLS, MUSE_CHARM_KEYS_SYMBOLS_CTRL);
    lv_obj_remove_style_all(kb);
    lv_obj_set_style_pad_gap(kb, muse_charm_px(2), 0);
    lv_obj_set_style_text_font(kb, muse_charm_font(MUSE_CHARM_LABEL), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(MUSE_CHARM_ON_SURFACE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(MUSE_CHARM_ON_PRIMARY), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_radius(kb, muse_charm_px(8), LV_PART_ITEMS);   /* CornerSmall */
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(MUSE_CHARM_SURFACE), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(MUSE_CHARM_SURFACE_HIGH), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(MUSE_CHARM_PRIMARY), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(kb, on_key, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(kb, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(kb, on_key_draw, LV_EVENT_DRAW_TASK_ADDED, NULL);
    return kb;
}

/* ---- Pickers (TimePicker.kt, DatePicker.kt, Picker.kt) ---- */

#define PICKER_OPTION_H 46
#define PICKER_OPTION_GAP 6
#define PICKER_MIN_W 48        /* minimumInteractiveComponentSize */
#define PICKER_FADE 33         /* %: GradientRatio, at the top and at the bottom */
#define CONFIRM_W 132
#define CONFIRM_H 56

static void on_pickers_draw(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int fade = lv_area_get_height(&a) * PICKER_FADE / 100;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_grad.dir = LV_GRAD_DIR_VER;
    d.bg_grad.stops_count = 2;
    d.bg_grad.stops[1].frac = 255;
    for (int bottom = 0; bottom < 2; bottom++) {
        lv_area_t band = { a.x1, bottom ? a.y2 - fade + 1 : a.y1, a.x2, bottom ? a.y2 : a.y1 + fade - 1 };
        for (int i = 0; i < 2; i++) {
            d.bg_grad.stops[i].color = lv_color_hex(MUSE_CHARM_BACKGROUND);
            d.bg_grad.stops[i].opa = i == bottom ? LV_OPA_COVER : LV_OPA_TRANSP;
        }
        lv_draw_rect(lv_event_get_layer(e), &d, &band);
    }
}

static void on_picker_pressed(lv_event_t *e)
{
    muse_charm_picker_activate(lv_event_get_current_target(e));
}

lv_obj_t *muse_charm_pickers(lv_obj_t *parent, int height_dp)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, muse_charm_px(height_dp));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(row, on_pickers_draw, LV_EVENT_DRAW_POST_END, NULL);
    return row;
}

lv_obj_t *muse_charm_picker(lv_obj_t *pickers, const char *options, bool repeat)
{
    const lv_font_t *font = &muse_font_charm_picker_480;
    int gap = muse_charm_px(PICKER_OPTION_H + PICKER_OPTION_GAP) - lv_font_get_line_height(font);
    lv_obj_t *r = lv_roller_create(pickers);
    lv_obj_remove_style_all(r);
    lv_obj_set_style_text_font(r, font, 0);
    lv_obj_set_style_text_font(r, font, LV_PART_SELECTED);
    lv_obj_set_style_text_line_space(r, gap, 0);
    lv_obj_set_style_text_line_space(r, gap, LV_PART_SELECTED);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, LV_PART_SELECTED);
    lv_obj_set_style_min_width(r, muse_charm_px(PICKER_MIN_W), 0);
    lv_obj_set_style_anim_duration(r, 200, 0);
    lv_roller_set_options(r, options, repeat ? LV_ROLLER_MODE_INFINITE : LV_ROLLER_MODE_NORMAL);
    lv_obj_set_height(r, lv_pct(100));
    lv_obj_set_style_text_color(r, lv_color_hex(MUSE_CHARM_ON_SURFACE_VARIANT), 0);
    lv_obj_set_style_text_color(r, lv_color_hex(MUSE_CHARM_ON_SURFACE_VARIANT), LV_PART_SELECTED);
    lv_obj_add_event_cb(r, on_picker_pressed, LV_EVENT_PRESSED, NULL);
    return r;
}

void muse_charm_picker_separator(lv_obj_t *pickers, const char *text)
{
    lv_obj_t *l = lv_label_create(pickers);
    lv_obj_set_style_text_font(l, &muse_font_charm_picker_480, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(MUSE_CHARM_ON_SURFACE_VARIANT), 0);
    lv_label_set_text(l, text);
}

void muse_charm_picker_activate(lv_obj_t *picker)
{
    lv_obj_t *row = lv_obj_get_parent(picker);
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++) {
        lv_obj_t *c = lv_obj_get_child(row, i);
        if (lv_obj_check_type(c, &lv_roller_class)) {
            lv_color_t color = lv_color_hex(c == picker ? MUSE_CHARM_ON_BACKGROUND : MUSE_CHARM_ON_SURFACE_VARIANT);
            lv_obj_set_style_text_color(c, color, 0);
            lv_obj_set_style_text_color(c, color, LV_PART_SELECTED);
        }
    }
    lv_obj_send_event(row, LV_EVENT_VALUE_CHANGED, picker);
}

lv_obj_t *muse_charm_confirm_button(lv_obj_t *parent)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, muse_charm_px(CONFIRM_W), muse_charm_px(CONFIRM_H));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_center(muse_charm_icon(b, MUSE_CHARM_ICON_CHECK, MUSE_CHARM_ON_PRIMARY));
    muse_charm_main_button(b, true);
    return b;
}

/* ---- AlertDialog ---- */

lv_obj_t *muse_charm_dialog(lv_obj_t *parent, const char *title, const char *detail)
{
    lv_obj_t *list = muse_charm_list(parent);
    lv_obj_set_style_pad_bottom(list, muse_charm_px(12), 0);   /* it fits its screen: nothing to scroll */
    lv_obj_t *l = muse_charm_label(muse_charm_header(list, title), MUSE_CHARM_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, detail);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return list;
}

lv_obj_t *muse_charm_dialog_detail(lv_obj_t *dialog) { return lv_obj_get_child(lv_obj_get_child(dialog, 0), 1); }

static lv_obj_t *s_alert;
static void (*s_on_dismiss)(void);

void muse_charm_alert_close(void)
{
    if (s_alert) {
        lv_obj_delete_async(s_alert);   /* it may be handling its own touch */
        s_alert = NULL;
    }
}

bool muse_charm_alert_shown(void) { return s_alert; }

void muse_charm_alert_dismiss(void)
{
    if (!s_alert) return;
    muse_charm_alert_close();
    if (s_on_dismiss) s_on_dismiss();
}

static void on_alert_button(lv_event_t *e)
{
    void (*action)(void) = lv_event_get_user_data(e);
    muse_charm_alert_close();
    if (action) {
        action();
    }
}

lv_obj_t *muse_charm_box(lv_obj_t *parent, lv_flex_flow_t flow, int gap)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(o, muse_charm_px(gap), 0);
    lv_obj_set_clickable(o, false);
    return o;
}

static void on_swipe(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) {
        lv_indev_wait_release(lv_indev_active());
        ((void (*)(void))lv_event_get_user_data(e))();
    }
}

void muse_charm_on_swipe_right(lv_obj_t *cover, void (*close)(void))
{
    lv_obj_remove_flag(cover, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cover, on_swipe, LV_EVENT_GESTURE, close);
}

/* What an alert is built on: opaque, over everything, taking every touch. */
static void alert_open(void)
{
    muse_charm_alert_close();
    s_on_dismiss = NULL;
    s_alert = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_alert);
    lv_obj_set_size(s_alert, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_alert, lv_color_hex(MUSE_CHARM_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(s_alert, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_alert, LV_OBJ_FLAG_SCROLLABLE);
    muse_charm_on_swipe_right(s_alert, muse_charm_alert_dismiss);
}

void muse_charm_alert(const char *title, const char *detail, const char *dismiss, void (*on_dismiss)(void),
                      const char *action, void (*on_action)(void))
{
    alert_open();
    s_on_dismiss = on_dismiss;
    lv_obj_t *list = muse_charm_dialog(s_alert, title, detail);
    lv_obj_t *b = muse_charm_text_button(list, NULL, dismiss, MUSE_CHARM_ON_SURFACE);
    muse_charm_main_button(b, true);
    lv_obj_add_event_cb(b, on_alert_button, LV_EVENT_CLICKED, on_dismiss);
    if (action) {
        b = muse_charm_text_button(list, NULL, action, MUSE_CHARM_ON_SURFACE);
        lv_obj_add_event_cb(b, on_alert_button, LV_EVENT_CLICKED, on_action);
    }
}

#define CHARGING_RING 136       /* dp */
#define CHARGING_FILL_MS 900
LV_FONT_DECLARE(muse_font_charm_face_time_480)

static void ring_line(lv_obj_t *ring, lv_part_t part, uint32_t color)
{
    lv_obj_set_style_arc_width(ring, muse_charm_px(8), part);
    lv_obj_set_style_arc_rounded(ring, true, part);
    lv_obj_set_style_arc_color(ring, lv_color_hex(color), part);
}

static void set_ring(void *ring, int32_t permille)
{
    lv_arc_set_value(ring, permille);
}

void muse_charm_charging(int pct, bool charging, const char *status)
{
    alert_open();
    lv_obj_add_event_cb(s_alert, on_alert_button, LV_EVENT_CLICKED, NULL);
    muse_charm_top_bar(s_alert);

    lv_obj_t *ring = lv_arc_create(s_alert);
    lv_obj_remove_style_all(ring);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(ring, muse_charm_px(CHARGING_RING), muse_charm_px(CHARGING_RING));
    lv_obj_align(ring, LV_ALIGN_CENTER, 0, muse_charm_px(2));
    lv_arc_set_rotation(ring, 270);
    lv_arc_set_bg_angles(ring, 0, 360);
    lv_arc_set_range(ring, 0, 1000);   /* finer steps than the level's, to fill smoothly */
    lv_arc_set_value(ring, 0);
    lv_anim_t fill;   /* deleting the ring ends it */
    lv_anim_init(&fill);
    lv_anim_set_var(&fill, ring);
    lv_anim_set_exec_cb(&fill, set_ring);
    lv_anim_set_values(&fill, 0, pct * 10);
    lv_anim_set_duration(&fill, CHARGING_FILL_MS);
    lv_anim_set_path_cb(&fill, lv_anim_path_ease_out);
    lv_anim_start(&fill);
    ring_line(ring, LV_PART_MAIN, MUSE_CHARM_SURFACE);
    ring_line(ring, LV_PART_INDICATOR, charging ? MUSE_CHARM_CHARGING : MUSE_CHARM_ON_BACKGROUND);

    lv_obj_t *number = lv_label_create(ring);
    lv_obj_set_style_text_font(number, &muse_font_charm_face_time_480, 0);
    lv_obj_set_style_text_color(number, lv_color_hex(MUSE_CHARM_ON_BACKGROUND), 0);
    lv_label_set_text_fmt(number, "%d", pct);
    lv_obj_align(number, LV_ALIGN_CENTER, -muse_charm_px(7), 0);   /* it and its "%" centred together */
    lv_obj_t *percent = lv_label_create(ring);   /* the large font has only digits */
    muse_charm_text(percent, MUSE_CHARM_TITLE);
    lv_obj_set_style_text_color(percent, lv_color_hex(MUSE_CHARM_ON_SURFACE_VARIANT), 0);
    lv_label_set_text(percent, "%");
    lv_obj_align_to(percent, number, LV_ALIGN_OUT_RIGHT_MID, muse_charm_px(2), 0);

    lv_obj_t *l = muse_charm_label(s_alert, MUSE_CHARM_LABEL, MUSE_CHARM_ON_BACKGROUND, status);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -muse_charm_px(14));
}

void muse_charm_cover(const char *text)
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
