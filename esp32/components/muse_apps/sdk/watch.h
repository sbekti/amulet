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

/* Material icons for FONT_ICON (the watch UI's own set). */
#define WATCH_ICON_PLAY "\xEE\x80\xB7"
#define WATCH_ICON_PAUSE "\xEE\x80\xB4"
#define WATCH_ICON_SKIP "\xEE\x81\x84"
#define WATCH_ICON_RESET "\xEF\x81\x93"
#define WATCH_ICON_CHECK "\xEE\x97\x8A"
#define WATCH_ICON_CLOSE "\xEE\x97\x8D"

/* Wear's round icon button: 48 dp, or 60 for the one main action. Set its icon as its label's text. */
static inline watch_action_t watch_icon_action(int x, int y, int size, int primary)
{
    watch_action_t a = watch_action(x, y, size, primary);
    ui_set(a.button, P_HEIGHT, watch_px(size));
    ui_set(a.button, P_RADIUS, RADIUS_CIRCLE);
    ui_set(a.label, P_TEXT_FONT, FONT_ICON);
    return a;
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

/* A full ring around the screen's edge (Wear's CircularProgressIndicator) holding what's left of 0 to max: it empties
 * clockwise from the top, as a timer's does. */
static inline int watch_ring(int max)
{
    int ring = ui_create(W_ARC, UI_ROOT);
    ui_set(ring, P_WIDTH, watch_px(236));
    ui_set(ring, P_HEIGHT, watch_px(236));
    ui_set(ring, P_CLICKABLE, 0);
    ui_set(ring, P_ROTATION, 270);
    ui_set(ring, P_BG_START_ANGLE, 0);
    ui_set(ring, P_BG_END_ANGLE, 360);
    ui_set(ring, P_ARC_MODE, ARC_REVERSE);
    ui_set(ring, P_MAX_VALUE, max);
    ui_set(ring, P_ARC_COLOR, MUSE_WATCH_SURFACE);
    ui_set(ring, P_ARC_WIDTH, watch_px(8));
    ui_style(ring, PART_INDICATOR, P_ARC_WIDTH, watch_px(8));
    ui_style(ring, PART_KNOB, P_OPA, 0);
    ui_align(ring, ALIGN_CENTER, 0, 0);
    return ring;
}
