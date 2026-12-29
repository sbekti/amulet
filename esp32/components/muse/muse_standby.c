#include "muse_standby.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "muse_board.h"
#include "muse_charm_ui.h"
#include "muse_clock.h"
#include "muse_orbit_core.h"
#include "muse_recorder.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_status_bar.h"
#include "muse_ui.h"

#define COLOR 0x999999
#define NIGHT_COLOR 0xff0000   /* no green or blue, which eyes used to the dark see best */
#define GAP 8         /* dp */
#define BATTERY_W 21  /* dp: an outline, for few lit pixels, filled up to the level */
#define BATTERY_H 11
#define LOW 20        /* percent: below it, the level is a number too */

LV_FONT_DECLARE(muse_font_charm_standby_480)

static lv_obj_t *s_screen, *s_block, *s_time, *s_battery, *s_fill, *s_tip, *s_date, *s_microphone, *s_rings, *s_alarm, *s_bolt, *s_level;

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

static void set_text(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text)) {
        lv_label_set_text(l, text);
    }
}

static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(o, muse_charm_px(GAP), 0);
    return o;
}

static lv_obj_t *part(lv_obj_t *parent, int w, int h, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, muse_charm_px(w), muse_charm_px(h));
    lv_obj_set_style_radius(o, muse_charm_px(radius), 0);
    return o;
}

/* An outline with the level in it, and its tip. */
static lv_obj_t *battery(lv_obj_t *parent)
{
    lv_obj_t *o = box(parent, LV_FLEX_FLOW_ROW), *body = part(o, BATTERY_W, BATTERY_H, 3);
    lv_obj_set_style_pad_gap(o, muse_charm_px(1), 0);
    lv_obj_set_style_border_width(body, muse_charm_px(1), 0);
    lv_obj_set_style_pad_all(body, muse_charm_px(1), 0);
    s_fill = part(body, 0, 0, 1);
    s_tip = part(o, 1, 4, 0);
    lv_obj_set_style_bg_opa(s_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(s_tip, LV_OPA_COVER, 0);
    return o;
}

static void set_color(uint32_t hex)
{
    const lv_color_t color = lv_color_hex(hex);
    if (lv_color_eq(lv_obj_get_style_text_color(s_block, 0), color)) return;
    lv_obj_set_style_text_color(s_block, color, 0);   /* the labels take it from here */
    lv_obj_set_style_border_color(lv_obj_get_parent(s_fill), color, 0);
    lv_obj_set_style_bg_color(s_fill, color, 0);
    lv_obj_set_style_bg_color(s_tip, color, 0);
}

void muse_standby_open(lv_obj_t *parent)
{
    muse_standby_close();
    s_screen = lv_obj_create(parent);
    lv_obj_remove_style_all(s_screen);
    lv_obj_set_size(s_screen, muse_board->width, muse_board->height);
    lv_obj_set_style_bg_color(s_screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_block = box(s_screen, LV_FLEX_FLOW_COLUMN);
    s_time = label(s_block, &muse_font_charm_standby_480);
    lv_obj_t *line = box(s_block, LV_FLEX_FLOW_ROW);
    s_date = label(line, muse_charm_font(MUSE_CHARM_LABEL));
    lv_obj_set_style_pad_right(s_date, muse_charm_px(GAP / 2), 0);
    s_microphone = muse_status_bar_microphone(line);
    s_bolt = label(line, muse_charm_status_font());
    s_battery = battery(line);
    s_level = label(line, muse_charm_font(MUSE_CHARM_LABEL));
    s_rings = box(s_block, LV_FLEX_FLOW_ROW);   /* a line of its own: beside the date it leaves no room to move */
    set_text(label(s_rings, muse_charm_status_font()), MUSE_CHARM_ICON_NOTIFICATIONS);
    s_alarm = label(s_rings, muse_charm_font(MUSE_CHARM_LABEL));
    muse_standby_tick();
}

int64_t muse_standby_minute(void)
{
    int64_t ms;
    int16_t offset;
    uint8_t flags;
    muse_clock_get(&ms, &offset, &flags);
    return (ms > 0 ? ms : lv_tick_get()) / 60000;
}

void muse_standby_tick(void)
{
    char time[24] = "", date[24] = "", alarm[16] = "", level[16] = "";
    bool night = false;
    struct tm tm;
    if (muse_clock_local(&tm)) {
        if (muse_clock_24h()) {
            strftime(time, sizeof(time), "%H:%M", &tm);
        } else {
            snprintf(time, sizeof(time), "%d:%02d", (tm.tm_hour + 11) % 12 + 1, tm.tm_min);
        }
        night = tm.tm_hour >= MUSE_STANDBY_NIGHT_FROM || tm.tm_hour < MUSE_STANDBY_NIGHT_TO;
        int n = strftime(date, sizeof(date), "%a, %b ", &tm);
        snprintf(date + n, sizeof(date) - n, "%d", tm.tm_mday);
    }
    muse_power_t power = muse_state_power();
    if (power.battery_pct >= 0) {
        if (power.battery_pct < LOW) snprintf(level, sizeof(level), "%d", power.battery_pct);
        lv_obj_set_size(s_fill, lv_pct(power.battery_pct), lv_pct(100));
    }
    lv_obj_set_hidden(s_battery, power.battery_pct < 0);
    lv_obj_set_hidden(s_bolt, !power.charging);
    lv_obj_set_hidden(s_level, !level[0]);
    lv_obj_set_hidden(s_microphone, !muse_recorder_on());
    lv_obj_set_hidden(s_rings, !muse_ui_next_alarm(alarm, sizeof(alarm)));
    set_color(night && muse_settings_standby_red() ? NIGHT_COLOR : COLOR);
    set_text(s_time, time);
    set_text(s_date, date);
    set_text(s_alarm, alarm);
    set_text(s_bolt, MUSE_CHARM_ICON_BOLT);
    set_text(s_level, level);

    lv_obj_update_layout(s_block);
    int left = muse_charm_px(MUSE_CHARM_INSET_SIDE), top = muse_charm_px(MUSE_CHARM_INSET_TOP), x, y;
    muse_orbit_place(muse_standby_minute(), muse_board->width - 2 * left - lv_obj_get_width(s_block),
                     muse_board->height - 2 * top - lv_obj_get_height(s_block), &x, &y);
    lv_obj_set_pos(s_block, left + x, top + y);
}

void muse_standby_close(void)
{
    if (s_screen) {
        lv_obj_delete(s_screen);
        s_screen = NULL;
    }
}
