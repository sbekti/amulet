#include "muse_battery_ui.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"

#include "muse_app_view.h"
#include "muse_battery_usage.h"
#include "muse_charm_ui.h"
#include "muse_clock.h"

LV_FONT_DECLARE(muse_font_charm_picker_480)
LV_FONT_DECLARE(muse_font_charm_digit_480)

#define SIDE 14          /* dp: where a button's label starts, as an info row's */
#define HOURS_H 88       /* dp, with the hours under the bars */
#define DAYS_H 104       /* with the days */
#define GRID MUSE_CHARM_SURFACE

typedef struct { lv_obj_t *box, *name, *time, *share; } user_row_t;
static EXT_RAM_BSS_ATTR struct {
    lv_obj_t *percent, *state, *ago, *hours, *daily[2], *verdict, *used[2], *average, *days, *users, *none;
    user_row_t rows[MUSE_USAGE_ROWS + 1];
    muse_usage_t usage;
    muse_usage_view_t view;
    int hour, minute;    /* local */
    int known;           /* there is something to draw; -1: nothing shown yet */
} s;

static void text(lv_obj_t *label, const char *to)
{
    if (strcmp(lv_label_get_text(label), to)) lv_label_set_text(label, to);
}

/* ---- Drawing ---- */

static void bar(lv_layer_t *layer, int x1, int x2, int top, int bottom, int radius, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.radius = radius;
    lv_area_t a = { x1, top, x2, bottom };
    lv_draw_rect(layer, &d, &a);
}

static void words(lv_layer_t *layer, const char *what, int x1, int x2, int y, lv_text_align_t align, const lv_font_t *font, uint32_t color)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = what;
    d.text_local = 1;
    d.font = font;
    d.color = lv_color_hex(color);
    d.align = align;
    lv_area_t a = { x1, y, x2, y + lv_font_get_line_height(font) };
    lv_draw_label(layer, &d, &a);
}

/* As the bolt over the status bar's battery: with a dark edge, over the bars. */
static void bolt(lv_layer_t *layer, int middle, int bottom)
{
    const lv_font_t *font = muse_charm_battery_font();
    int w = muse_charm_px(20), y = bottom - lv_font_get_line_height(font);
    for (int dx = -2; dx <= 2; dx += 2) {
        for (int dy = -2; dy <= 2; dy += 2) {
            words(layer, MUSE_CHARM_ICON_BOLT, middle - w + dx, middle + w + dx, y + dy, LV_TEXT_ALIGN_CENTER, font, MUSE_CHARM_BACKGROUND);
        }
    }
    words(layer, MUSE_CHARM_ICON_BOLT, middle - w, middle + w, y, LV_TEXT_ALIGN_CENTER, font, MUSE_CHARM_ON_BACKGROUND);
}

/* A bar for each half hour, now at the right. */
static void draw_hours(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_font_t *font = muse_charm_font(MUSE_CHARM_BODY);
    int line = lv_font_get_line_height(font);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int right = a.x2 - muse_charm_px(36), w = right - a.x1, top = a.y1 + line / 2, bottom = a.y2 - line, h = bottom - top;
    static const char *const NAMES[] = { "0", "50", "100%" };
    for (int i = 0; i < 3; i++) {
        int y = bottom - h * i / 2;
        bar(layer, a.x1, right, y, y + 1, 0, GRID);
        words(layer, NAMES[i], right, a.x2, y - line / 2, LV_TEXT_ALIGN_RIGHT, font, MUSE_CHARM_OUTLINE);
    }
    int now = s.hour * 2 + s.minute / 30, charged = -1;
    for (int i = 0; i <= MUSE_USAGE_HALVES; i++) {
        int x = a.x1 + w * i / MUSE_USAGE_HALVES;
        bool charges = i < MUSE_USAGE_HALVES && s.view.charged[i];
        if (i < MUSE_USAGE_HALVES && s.view.level[i] >= 0) {
            bar(layer, x, a.x1 + w * (i + 1) / MUSE_USAGE_HALVES - 3, bottom - LV_MAX(h * s.view.level[i] / 100, 2), bottom, 2,
                charges ? MUSE_CHARM_CHARGING : MUSE_CHARM_PLOT);
        }
        if (charges && charged < 0) charged = i;
        if (!charges && charged >= 0) {
            bolt(layer, (a.x1 + w * charged / MUSE_USAGE_HALVES + x) / 2, bottom - 2);
            charged = -1;
        }
        int half = (now + 1 + i) % 48;   /* of the day, where this bar starts */
        if (i == MUSE_USAGE_HALVES || half % 24) continue;
        const char *name = muse_clock_24h() ? half ? "12:00" : "0:00" : half ? "12 PM" : "12 AM";
        int wide = muse_charm_px(40), at = LV_MIN(x, right - wide);
        words(layer, name, at, at + wide, bottom + 4, at < x ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, font, MUSE_CHARM_OUTLINE);
    }
}

/* Today is as its number over the chart, the other days are dimmer, and the dashed line is the average. */
static void draw_days(lv_event_t *e)
{
    static const char *const DAYS[] = { "S", "M", "T", "W", "T", "F", "S" };
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_font_t *font = muse_charm_font(MUSE_CHARM_SECONDARY);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int bottom = a.y2 - lv_font_get_line_height(font), h = bottom - a.y1, w = lv_area_get_width(&a), most = LV_MAX(s.view.average, 1);
    for (int i = 0; i < MUSE_USAGE_DAYS; i++) most = LV_MAX(most, s.view.days[i]);
    bar(layer, a.x1, a.x2, bottom, bottom + 1, 0, GRID);
    for (int i = 0; i < MUSE_USAGE_DAYS; i++) {
        int x1 = a.x1 + w * i / MUSE_USAGE_DAYS, x2 = a.x1 + w * (i + 1) / MUSE_USAGE_DAYS, gap = muse_charm_px(4);
        bool today = i == MUSE_USAGE_DAYS - 1;
        if (s.view.days[i]) {
            bar(layer, x1 + gap, x2 - gap, bottom - LV_MAX(h * s.view.days[i] / most, 4), bottom, muse_charm_px(4), today ? MUSE_CHARM_PRIMARY : MUSE_CHARM_PLOT_LOW);
        }
        words(layer, DAYS[(s.usage.day + 5 + i) % 7], x1, x2, bottom + 4, LV_TEXT_ALIGN_CENTER, font,   /* 1970 began on a Thursday */
              today ? MUSE_CHARM_PRIMARY : MUSE_CHARM_ON_SURFACE_VARIANT);
    }
    if (!s.view.average) return;
    int y = bottom - h * s.view.average / most;
    for (int x = a.x1; x < a.x2; x += muse_charm_px(8)) bar(layer, x, x + muse_charm_px(4), y, y + 1, 0, MUSE_CHARM_ON_SURFACE_VARIANT);
}

/* ---- The page ---- */

static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow, int height)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(b, lv_pct(100), height);
    lv_obj_set_flex_flow(b, flow);
    return b;
}

static lv_obj_t *chart(lv_obj_t *list, int dp, lv_event_cb_t draw)
{
    lv_obj_t *c = box(list, LV_FLEX_FLOW_ROW, muse_charm_px(dp));
    lv_obj_set_width(c, muse_charm_px(216 - 2 * SIDE));
    lv_obj_set_style_margin_ver(c, muse_charm_px(4), 0);
    lv_obj_add_event_cb(c, draw, LV_EVENT_DRAW_MAIN_END, NULL);
    return c;
}

/* A number with a smaller percent sign on its line. */
static lv_obj_t *percent(lv_obj_t *parent, const lv_font_t *font, muse_charm_text_t sign, uint32_t color)
{
    lv_obj_t *b = box(parent, LV_FLEX_FLOW_ROW, LV_SIZE_CONTENT);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(b, muse_charm_px(2), 0);
    lv_obj_t *number = lv_label_create(b);
    lv_obj_set_style_text_font(number, font, 0);
    lv_obj_set_style_text_color(number, lv_color_hex(color), 0);
    lv_label_set_text(number, "");
    lv_obj_set_style_margin_bottom(muse_charm_label(b, sign, color, "%"), font->base_line - muse_charm_font(sign)->base_line, 0);   /* on one line */
    return number;
}

static lv_obj_t *padded(lv_obj_t *list, lv_flex_flow_t flow)
{
    lv_obj_t *b = box(list, flow, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(b, muse_charm_px(SIDE), 0);
    lv_obj_set_style_pad_ver(b, muse_charm_px(4), 0);
    return b;
}

void muse_battery_ui_build(lv_obj_t *list)
{
    memset(&s, 0, sizeof(s));
    s.known = -1;
    lv_obj_t *now = padded(list, LV_FLEX_FLOW_COLUMN);
    s.percent = percent(now, &muse_font_charm_picker_480, MUSE_CHARM_TITLE, MUSE_CHARM_ON_BACKGROUND);
    s.state = muse_charm_label(now, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, "");
    lv_obj_set_width(s.state, lv_pct(100));   /* it wraps */
    s.ago = muse_charm_label(now, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, "");
    s.hours = chart(list, HOURS_H, draw_hours);

    s.daily[0] = muse_charm_subheader(list);
    muse_charm_label(s.daily[0], MUSE_CHARM_SUBTITLE, MUSE_CHARM_ON_SURFACE, "Daily Usage");
    s.daily[1] = padded(list, LV_FLEX_FLOW_COLUMN);
    s.verdict = muse_charm_label(s.daily[1], MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, "");
    lv_obj_t *both = box(s.daily[1], LV_FLEX_FLOW_ROW, LV_SIZE_CONTENT);
    lv_obj_set_style_margin_top(both, muse_charm_px(8), 0);
    for (int i = 0; i < 2; i++) {
        uint32_t color = i ? MUSE_CHARM_ON_SURFACE_VARIANT : MUSE_CHARM_PRIMARY;
        lv_obj_t *half = box(both, LV_FLEX_FLOW_COLUMN, LV_SIZE_CONTENT);
        lv_obj_set_width(half, lv_pct(50));
        muse_charm_label(half, MUSE_CHARM_SECONDARY, color, i ? "Average" : "Today");
        s.used[i] = percent(half, &muse_font_charm_digit_480, MUSE_CHARM_SECONDARY, color);
        if (i) s.average = half;
    }
    s.days = chart(list, DAYS_H, draw_days);

    s.users = muse_charm_subheader(list);
    muse_charm_label(s.users, MUSE_CHARM_SUBTITLE, MUSE_CHARM_ON_SURFACE, "Used Today");
    s.none = padded(list, LV_FLEX_FLOW_COLUMN);
    muse_charm_label(s.none, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, "Nothing yet");
    for (int i = 0; i <= MUSE_USAGE_ROWS; i++) {
        user_row_t *r = &s.rows[i];
        r->box = padded(list, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r->box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *left = box(r->box, LV_FLEX_FLOW_COLUMN, LV_SIZE_CONTENT);
        lv_obj_set_width(left, lv_pct(76));
        r->name = muse_charm_label(left, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, "");
        lv_obj_set_width(r->name, lv_pct(100));
        lv_label_set_long_mode(r->name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(r->name, lv_font_get_line_height(muse_charm_font(MUSE_CHARM_LABEL)));
        r->time = muse_charm_label(left, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, "");
        r->share = muse_charm_label(r->box, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE_VARIANT, "");
    }
}

static const char *name_of(const char *id, char title[MUSE_APP_TITLE_MAX])
{
    if (!id[0]) return "Other";
    if (!strcmp(id, MUSE_USAGE_MUSE)) return "Muse";
    if (!strcmp(id, MUSE_USAGE_HOME)) return "Home";
    if (!strcmp(id, MUSE_USAGE_ASLEEP)) return "Asleep";
    return muse_app_view_title(id, title) ? title : id;
}

static const char *span(int minutes, char out[24])
{
    if (minutes < 60) snprintf(out, 24, "%d min", minutes);
    else if (minutes % 60 && minutes < 10 * 60) snprintf(out, 24, "%d h %d min", minutes / 60, minutes % 60);
    else snprintf(out, 24, "%d h", minutes / 60);
    return out;
}

static void show_now(const muse_power_t *power, const char *charging, bool clock)
{
    char words[48] = "", ago[32] = "", time_[24];
    snprintf(words, sizeof(words), "%d", power->battery_pct);
    text(s.percent, words);
    if (power->usb && !power->charge_done) snprintf(words, sizeof(words), "%s", charging);
    else if (s.usage.charged_to) {
        snprintf(words, sizeof(words), "Last charged to %d%%", s.usage.charged_to);
        int64_t minutes = (time(NULL) - (int64_t)s.usage.charged_at) / 60;
        if (!clock || minutes < 0) ago[0] = 0;   /* nobody knows */
        else if (minutes < 1) strcpy(ago, "Just now");
        else if (minutes < 24 * 60) snprintf(ago, sizeof(ago), "%s ago", span(minutes < 60 ? (int)minutes : (int)minutes / 60 * 60, time_));
        else snprintf(ago, sizeof(ago), "%d %s ago", (int)(minutes / 1440), minutes < 2880 ? "day" : "days");
    } else words[0] = 0;
    text(s.state, words);
    text(s.ago, ago);
    lv_obj_set_hidden(s.state, !words[0]);
    lv_obj_set_hidden(s.ago, !ago[0]);
}

void muse_battery_ui_update(const muse_power_t *power, const char *charging)
{
    struct tm local = { 0 };
    bool clock = muse_clock_local(&local);
    muse_battery_usage_read(&s.usage);
    lv_obj_set_hidden(lv_obj_get_parent(s.percent), power->battery_pct < 0);
    if (power->battery_pct >= 0) show_now(power, charging, clock);
    else {
        text(s.state, "No battery");
        lv_obj_set_hidden(s.state, false);
        lv_obj_set_hidden(s.ago, true);
    }

    muse_usage_view_t view;
    muse_usage_view(&s.usage, local.tm_hour, local.tm_min, &view);
    int known = power->battery_pct >= 0 && clock && s.usage.version;
    bool half = local.tm_hour * 2 + local.tm_min / 30 != s.hour * 2 + s.minute / 30;
    if (known == s.known && !half && !memcmp(&view, &s.view, sizeof(view))) return;
    bool redraw = known != s.known || half || memcmp(&view, &s.view, offsetof(muse_usage_view_t, usual));   /* what the charts have */
    s.view = view;
    s.known = known;
    s.hour = local.tm_hour;
    s.minute = local.tm_min;

    int today = s.view.days[MUSE_USAGE_DAYS - 1], usual = s.view.usual;
    lv_obj_t *const charts[] = { s.hours, s.daily[0], s.daily[1], s.days, s.users };
    for (size_t i = 0; i < sizeof(charts) / sizeof(charts[0]); i++) lv_obj_set_hidden(charts[i], !known);
    text(s.verdict, today * 5 < usual * 4 ? "Less than usual today" : today * 5 > usual * 6 ? "More than usual today" : "About as usual today");
    lv_obj_set_hidden(s.verdict, !usual);
    char number[12];
    snprintf(number, sizeof(number), "%d", today);
    text(s.used[0], number);
    snprintf(number, sizeof(number), "%d", s.view.average);
    text(s.used[1], number);
    lv_obj_set_hidden(s.average, !s.view.average);
    lv_obj_set_hidden(s.none, !known || s.view.rows);
    for (int i = 0; i <= MUSE_USAGE_ROWS; i++) {
        lv_obj_set_hidden(s.rows[i].box, !known || i >= s.view.rows);
        if (i >= s.view.rows) continue;
        char title[MUSE_APP_TITLE_MAX], time_[24];
        text(s.rows[i].name, name_of(s.view.row[i].id, title));
        text(s.rows[i].time, span(s.view.row[i].minutes, time_));
        snprintf(number, sizeof(number), "%d%%", s.view.row[i].share);
        text(s.rows[i].share, number);
    }
    if (!redraw) return;
    lv_obj_invalidate(s.hours);
    lv_obj_invalidate(s.days);
}
