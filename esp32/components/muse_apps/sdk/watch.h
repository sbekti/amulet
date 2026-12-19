#pragma once

#include "gadget.h"
#include "watch_colors.h"

/* Wear controls in dp on a 240 dp watch. Positions are relative to the screen centre. */
static inline int watch_px(int dp)
{
    int w = sys_info(INFO_SCREEN_WIDTH), h = sys_info(INFO_SCREEN_HEIGHT);
    return dp * (w < h ? w : h) / 240;
}

static inline int watch_label(int parent, int font, int y)
{
    int l = ui_create(W_LABEL, parent);
    ui_set(l, P_TEXT_FONT, font);
    ui_align(l, ALIGN_CENTER, 0, watch_px(y));
    return l;
}

typedef struct {
    int button, label;
} watch_action_t;

static inline watch_action_t watch_action(int x, int y, int width, int primary)
{
    int b = ui_create(W_BUTTON, UI_ROOT);
    ui_set(b, P_WIDTH, watch_px(width));
    ui_set(b, P_HEIGHT, watch_px(48));
    ui_set(b, P_PAD_ALL, 0);
    ui_align(b, ALIGN_CENTER, watch_px(x), watch_px(y));
    ui_on(b, UI_CLICKED);
    int l = watch_label(b, FONT_BODY, 0);
    if (!primary) {
        ui_set(b, P_BG_COLOR, MUSE_WATCH_SURFACE);
        ui_style(b, STATE_PRESSED, P_BG_COLOR, MUSE_WATCH_SURFACE_HIGH);
        ui_set(l, P_TEXT_COLOR, MUSE_WATCH_ON_SURFACE);
    }
    return (watch_action_t){b, l};
}

static inline int watch_progress(int y, int width)
{
    int bar = ui_create(W_BAR, UI_ROOT);
    ui_set(bar, P_WIDTH, watch_px(width));
    ui_set(bar, P_HEIGHT, watch_px(5));
    ui_set(bar, P_MAX_VALUE, watch_px(width));
    ui_align(bar, ALIGN_CENTER, 0, watch_px(y));
    return bar;
}

static inline int watch_dial(int y, int diameter)
{
    int arc = ui_create(W_ARC, UI_ROOT);
    ui_set(arc, P_WIDTH, watch_px(diameter));
    ui_set(arc, P_HEIGHT, watch_px(diameter));
    ui_set(arc, P_CLICKABLE, 0);
    ui_set(arc, P_BG_START_ANGLE, 135);
    ui_set(arc, P_BG_END_ANGLE, 45);
    ui_set(arc, P_MAX_VALUE, 270);
    ui_set(arc, P_ARC_COLOR, MUSE_WATCH_SURFACE);
    ui_set(arc, P_ARC_WIDTH, watch_px(6));
    ui_style(arc, PART_INDICATOR, P_ARC_WIDTH, watch_px(6));
    ui_style(arc, PART_KNOB, P_OPA, 0);
    ui_align(arc, ALIGN_CENTER, 0, watch_px(y));
    return arc;
}
