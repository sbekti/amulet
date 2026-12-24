#include "muse_standby.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "muse_board.h"
#include "muse_charm_ui.h"
#include "muse_clock.h"
#include "muse_orbit_core.h"
#include "muse_state.h"

#define COLOR 0x999999
#define GAP 8   /* dp */

LV_FONT_DECLARE(muse_font_charm_standby_480)

static lv_obj_t *s_screen, *s_block, *s_time, *s_date, *s_bolt, *s_level;

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(COLOR), 0);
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
    s_bolt = label(line, muse_charm_status_font());
    s_level = label(line, muse_charm_font(MUSE_CHARM_LABEL));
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
    char time[24] = "", date[24] = "", level[16] = "";
    struct tm tm;
    if (muse_clock_local(&tm)) {
        if (muse_clock_24h()) {
            strftime(time, sizeof(time), "%H:%M", &tm);
        } else {
            snprintf(time, sizeof(time), "%d:%02d", (tm.tm_hour + 11) % 12 + 1, tm.tm_min);
        }
        int n = strftime(date, sizeof(date), "%a, %b ", &tm);
        snprintf(date + n, sizeof(date) - n, "%d", tm.tm_mday);
    }
    muse_power_t power = muse_state_power();
    if (power.battery_pct >= 0) {
        snprintf(level, sizeof(level), "%d%%", power.battery_pct);
    }
    set_text(s_time, time);
    set_text(s_date, date);
    set_text(s_bolt, power.charging ? MUSE_CHARM_ICON_BOLT : "");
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
