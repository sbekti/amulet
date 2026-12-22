#pragma once

#include "gadget.h"
#include "charm_colors.h"

/* Wear controls in dp on a 240 dp charm. Positions are relative to the screen centre. */
static inline int charm_px(int dp)
{
    int w = sys_info(INFO_SCREEN_WIDTH), h = sys_info(INFO_SCREEN_HEIGHT);
    return dp * (w < h ? w : h) / 240;
}

static inline int charm_label(int parent, int font, int y)
{
    int l = ui_create(W_LABEL, parent);
    ui_set(l, P_TEXT_FONT, font);
    ui_align(l, ALIGN_CENTER, 0, charm_px(y));
    return l;
}

typedef struct {
    int button, label;
} charm_action_t;

static inline charm_action_t charm_action(int x, int y, int width, int primary)
{
    int b = ui_create(W_BUTTON, UI_ROOT);
    ui_set(b, P_WIDTH, charm_px(width));
    ui_set(b, P_HEIGHT, charm_px(48));
    ui_set(b, P_PAD_ALL, 0);
    ui_align(b, ALIGN_CENTER, charm_px(x), charm_px(y));
    ui_on(b, UI_CLICKED);
    int l = charm_label(b, FONT_BODY, 0);
    if (!primary) {
        ui_set(b, P_BG_COLOR, MUSE_CHARM_SURFACE);
        ui_style(b, STATE_PRESSED, P_BG_COLOR, MUSE_CHARM_SURFACE_HIGH);
        ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    }
    return (charm_action_t){b, l};
}

/* Material icons for FONT_ICON (the charm UI's own set). */
#define CHARM_ICON_PLAY "\xEE\x80\xB7"
#define CHARM_ICON_PAUSE "\xEE\x80\xB4"
#define CHARM_ICON_SKIP "\xEE\x81\x84"
#define CHARM_ICON_RESET "\xEF\x81\x93"
#define CHARM_ICON_CHECK "\xEE\x97\x8A"
#define CHARM_ICON_CLOSE "\xEE\x97\x8D"

/* Wear's round icon button: 48 dp, or 60 for the one main action. Set its icon as its label's text. */
static inline charm_action_t charm_icon_action(int x, int y, int size, int primary)
{
    charm_action_t a = charm_action(x, y, size, primary);
    ui_set(a.button, P_HEIGHT, charm_px(size));
    ui_set(a.button, P_RADIUS, RADIUS_CIRCLE);
    ui_set(a.label, P_TEXT_FONT, FONT_ICON);
    return a;
}

static inline int charm_progress(int y, int width)
{
    int bar = ui_create(W_BAR, UI_ROOT);
    ui_set(bar, P_WIDTH, charm_px(width));
    ui_set(bar, P_HEIGHT, charm_px(5));
    ui_set(bar, P_MAX_VALUE, charm_px(width));
    ui_align(bar, ALIGN_CENTER, 0, charm_px(y));
    return bar;
}

/* A full ring around the screen's edge (Wear's CircularProgressIndicator) holding what's left of 0 to max: it empties
 * clockwise from the top, as a timer's does. */
static inline int charm_ring(int max)
{
    int ring = ui_create(W_ARC, UI_ROOT);
    ui_set(ring, P_WIDTH, charm_px(236));
    ui_set(ring, P_HEIGHT, charm_px(236));
    ui_set(ring, P_CLICKABLE, 0);
    ui_set(ring, P_ROTATION, 270);
    ui_set(ring, P_BG_START_ANGLE, 0);
    ui_set(ring, P_BG_END_ANGLE, 360);
    ui_set(ring, P_ARC_MODE, ARC_REVERSE);
    ui_set(ring, P_MAX_VALUE, max);
    ui_set(ring, P_ARC_COLOR, MUSE_CHARM_SURFACE);
    ui_set(ring, P_ARC_WIDTH, charm_px(8));
    ui_style(ring, PART_INDICATOR, P_ARC_WIDTH, charm_px(8));
    ui_style(ring, PART_KNOB, P_OPA, 0);
    ui_align(ring, ALIGN_CENTER, 0, 0);
    return ring;
}

/* What's left of total, on a ring of 360. */
static inline void charm_ring_left(int ring, int left_ms, int total_ms)
{
    int per_degree = total_ms / 360;
    int degrees = per_degree ? (left_ms + per_degree - 1) / per_degree : 0;
    ui_set(ring, P_VALUE, degrees < 360 ? degrees : 360);
}

/* An invisible box around the screen's centre, to lay out or hide what's in it together. */
static inline int charm_box(int y, int width, int height)
{
    int box = ui_create(W_OBJ, UI_ROOT);
    ui_set(box, P_WIDTH, charm_px(width));
    ui_set(box, P_HEIGHT, charm_px(height));
    ui_set(box, P_BG_OPA, 0);
    ui_set(box, P_RADIUS, 0);
    ui_set(box, P_PAD_ALL, 0);
    ui_set(box, P_SCROLLABLE, 0);
    ui_align(box, ALIGN_CENTER, 0, charm_px(y));
    return box;
}

/* At least two digits. */
static inline char *charm_two_digits(char *s, int v)
{
    if (v >= 100) s = charm_two_digits(s, v / 10), v %= 10;
    else *s++ = (char)('0' + v / 10), v %= 10;
    *s++ = (char)('0' + v);
    return s;
}

/* "MM:SS", or "HH:MM:SS" from an hour. Returns its end: up to 10 bytes, and the 0 is the caller's. */
static inline char *charm_time(char *s, int seconds)
{
    if (seconds >= 3600) {
        s = charm_two_digits(s, seconds / 3600);
        *s++ = ':';
    }
    s = charm_two_digits(s, seconds / 60 % 60);
    *s++ = ':';
    return charm_two_digits(s, seconds % 60);
}

/* A big time under a title. While the screen is dim (EV_SCREEN 2) it's whole minutes, grey, with "min" in the title's
 * place under it. */
typedef struct {
    int title, time, unit, dim, shown;
} charm_clock_t;

static inline charm_clock_t charm_clock(int y)
{
    charm_clock_t c = {.shown = -1};
    c.title = charm_label(UI_ROOT, FONT_BODY, y - 30);
    ui_set_text(c.title, P_TEXT, "");
    c.unit = charm_label(UI_ROOT, FONT_BODY, y + 30);
    ui_set_text(c.unit, P_TEXT, "min");
    ui_set(c.unit, P_TEXT_COLOR, 0x6e6a80);
    ui_set(c.unit, P_HIDDEN, 1);
    c.time = charm_label(UI_ROOT, FONT_DISPLAY, y);
    ui_set(c.time, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    return c;
}

static inline void charm_clock_dim(charm_clock_t *c, int dim)
{
    c->dim = dim;
    c->shown = -1;
    ui_set(c->time, P_TEXT_COLOR, dim ? 0x6e6a80 : MUSE_CHARM_ON_SURFACE);
    ui_set(c->unit, P_HIDDEN, !dim);
    ui_set(c->title, P_HIDDEN, dim);
}

/* A countdown rounds up: 0 is when it's over. */
static inline void charm_clock_show(charm_clock_t *c, int ms, int countdown)
{
    int unit = c->dim ? 60000 : 1000;
    int value = ms / unit + (countdown && ms % unit);
    if (value == c->shown) return;
    c->shown = value;
    char text[12];
    *(c->dim ? charm_two_digits(text, value) : charm_time(text, value)) = 0;
    ui_set_text(c->time, P_TEXT, text);
}

/* Notes on the speaker, for an app that "uses" it. */
typedef struct {
    short hz, ms;
} charm_note_t;

static inline void charm_play(const charm_note_t *notes, int count)
{
    int speaker = dev_find(DEV_SPEAKER);
    int tone = speaker >= 0 ? dev_action(speaker, "tone") : -1;
    for (int i = 0; tone >= 0 && i < count; i++) {
        float p[3] = {notes[i].hz, notes[i].ms, 80};
        dev_call(speaker, tone, p, sizeof p, "");
    }
}

/* From on_event: the button (BUTTON_) just let go after a press this app saw begin, or 0. */
static inline int charm_button_up(int type, int a, int b)
{
    static int pressed;
    if (type != EV_BUTTON) return 0;
    int up = b == BTN_UP && pressed == a ? a : 0;
    pressed = b == BTN_DOWN ? a : 0;
    return up;
}
