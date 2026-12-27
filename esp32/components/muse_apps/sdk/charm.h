#pragma once

#include "gadget.h"
#include "charm_colors.h"
#include "charm_icons.h"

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
    if (font == FONT_BODY) ui_set(l, P_TEXT_LETTER_SPACE, 1);   /* as Settings' text */
    ui_align(l, ALIGN_CENTER, 0, charm_px(y));
    return l;
}

/* What charm_tap() needs to hear from whatever can be tapped: ui_on(object, CHARM_TAP). The buttons and lists here have it. */
#define CHARM_TAP (UI_PRESSED | UI_CLICKED)
#define CHARM_LIST_WIDTH 216   /* dp: Wear's side margins, 5.2 %, as the firmware's lists have */

typedef struct {
    int button, label;
} charm_action_t;

/* A plain shape in one color, such as a dot, a bar or a card. Touches go through it. The caller aligns it. */
static inline int charm_shape(int parent, int width, int height, int radius, int color)
{
    int o = ui_create(W_OBJ, parent);
    ui_set(o, P_WIDTH, charm_px(width));
    ui_set(o, P_HEIGHT, charm_px(height));
    ui_set(o, P_RADIUS, charm_px(radius));
    ui_set(o, P_PAD_ALL, 0);
    ui_set(o, P_BG_COLOR, color);
    ui_set(o, P_CLICKABLE, 0);
    ui_set(o, P_SCROLLABLE, 0);
    return o;
}

static inline charm_action_t charm_action(int x, int y, int width, int primary)
{
    int b = ui_create(W_BUTTON, UI_ROOT);
    ui_set(b, P_WIDTH, charm_px(width));
    ui_set(b, P_HEIGHT, charm_px(48));
    ui_set(b, P_PAD_ALL, 0);
    ui_align(b, ALIGN_CENTER, charm_px(x), charm_px(y));
    ui_on(b, CHARM_TAP);
    int l = charm_label(b, FONT_BODY, 0);
    if (!primary) {
        ui_set(b, P_BG_COLOR, MUSE_CHARM_SURFACE);
        ui_style(b, STATE_PRESSED, P_BG_COLOR, MUSE_CHARM_SURFACE_HIGH);
        ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    }
    return (charm_action_t){b, l};
}

/* Body text on lines of its own width in dp, each one centered. */
static inline int charm_lines(int y, int width, int color)
{
    int l = charm_label(UI_ROOT, FONT_BODY, y);
    ui_set(l, P_WIDTH, charm_px(width));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_TEXT_COLOR, color);
    return l;
}

/* A screen of its own with a message and, unless it's 0, a button for what to do about it. .button is 0 without one. */
static inline charm_action_t charm_message(const char *message, const char *action)
{
    charm_action_t a = {0, 0};
    ui_clean(UI_ROOT);
    ui_set_text(charm_lines(action ? -36 : 0, 204, MUSE_CHARM_ON_SURFACE), P_TEXT, message);
    if (action) {
        a = charm_action(0, 62, 180, 1);
        ui_set_text(a.label, P_TEXT, action);
    }
    return a;
}

/* Material's look for what can't be used now: 38 %. A disabled button takes no taps, but one made just before still comes. */
static inline void charm_enable(charm_action_t a, int on)
{
    ui_set(a.button, P_DISABLED, !on);
    ui_set(a.button, P_OPA, on ? 255 : 97);
}

/* Wear's round icon button: 48 dp, or 60 for the one main action. Set its icon as its label's text. */
static inline charm_action_t charm_icon_action(int x, int y, int size, int primary)
{
    charm_action_t a = charm_action(x, y, size, primary);
    ui_set(a.button, P_HEIGHT, charm_px(size));
    ui_set(a.button, P_RADIUS, RADIUS_CIRCLE);
    ui_set(a.label, P_TEXT_FONT, FONT_ICON);
    return a;
}

/* An icon that's on or off (Wear's IconToggleButton): only its circle comes and goes. */
static inline void charm_toggle(charm_action_t a, int on)
{
    ui_set(a.button, P_BG_OPA, on ? 255 : 0);
    ui_set(a.button, P_BG_COLOR, MUSE_CHARM_PRIMARY_CONTAINER);
    ui_set(a.label, P_TEXT_COLOR, on ? MUSE_CHARM_PRIMARY : MUSE_CHARM_ON_SURFACE_VARIANT);
}

/* Which of a few pages this is, at the screen's foot (Wear's HorizontalPageIndicator). */
static inline void charm_page_dots(int parent, int pages, int page)
{
    for (int i = 0; i < pages; i++) {
        int dot = charm_shape(parent, 4, 4, 2, i == page ? MUSE_CHARM_ON_SURFACE : MUSE_CHARM_OUTLINE);
        ui_set(dot, P_BG_OPA, i == page ? 255 : 128);
        ui_align(dot, ALIGN_CENTER, charm_px(8) * i - charm_px(4) * (pages - 1), charm_px(115));
    }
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

/* Text, piece by piece into the caller's buffer. Both end it with a 0 and return its end, for the next piece. */
static inline char *charm_add_text(char *to, const char *text)
{
    while (*text) *to++ = *text++;
    *to = 0;
    return to;
}

/* n is 0 or more. */
static inline char *charm_add_number(char *to, int n)
{
    if (n >= 10) to = charm_add_number(to, n / 10);
    *to++ = (char)('0' + n % 10);
    *to = 0;
    return to;
}

/* At least two digits. */
static inline char *charm_two_digits(char *s, int v)
{
    if (v >= 100) s = charm_two_digits(s, v / 10), v %= 10;
    else *s++ = (char)('0' + v / 10), v %= 10;
    *s++ = (char)('0' + v);
    return s;
}

/* "23:41", or "11:41" for a 12-hour clock: the time of day, in minutes, as the charm shows its own. */
static inline char *charm_time_of_day(char *s, int minutes)
{
    int hour = minutes / 60;
    s = sys_info(INFO_CLOCK_24H) == 1 ? charm_two_digits(s, hour) : charm_add_number(s, (hour + 11) % 12 + 1);
    *s++ = ':';
    return charm_two_digits(s, minutes % 60);
}

/* "23:41", or "11:41" with AM or PM after the sign, such as a space or a line's end; without one, neither. Ends the string. */
static inline char *charm_clock_text(char *s, int minutes, char sign)
{
    s = charm_time_of_day(s, minutes);
    *s = 0;
    if (sys_info(INFO_CLOCK_24H) == 1 || !sign) return s;
    *s++ = sign;
    return charm_add_text(s, minutes < 12 * 60 ? "AM" : "PM");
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

/* A big time under a title. While the screen is dim (EV_SCREEN 2) it's whole minutes, grey, with "min" under them. */
typedef struct {
    int title, time, unit, dim, shown;
} charm_clock_t;

static inline charm_clock_t charm_clock(int y)
{
    charm_clock_t c = {.shown = -1};
    c.title = charm_label(UI_ROOT, FONT_BODY, y - 30);
    ui_set_text(c.title, P_TEXT, "");
    ui_set(c.title, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    c.unit = charm_label(UI_ROOT, FONT_BODY, y + 30);
    ui_set_text(c.unit, P_TEXT, "min");
    ui_set(c.unit, P_TEXT_COLOR, MUSE_CHARM_DIM);
    ui_set(c.unit, P_HIDDEN, 1);
    c.time = charm_label(UI_ROOT, FONT_DISPLAY, y);
    ui_set(c.time, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    return c;
}

static inline void charm_clock_dim(charm_clock_t *c, int dim)
{
    c->dim = dim;
    c->shown = -1;
    ui_set(c->time, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE);
    ui_set(c->title, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE);
    ui_set(c->unit, P_HIDDEN, !dim);
}

/* A countdown rounds up: 0 is when it's over. */
static inline void charm_clock_show(charm_clock_t *c, int ms, int countdown)
{
    int unit = c->dim ? 60000 : 1000;
    int value = ms / unit + (countdown && ms % unit);
    if (value == c->shown) return;
    c->shown = value;
    char text[12];
    *(c->dim ? charm_add_number(text, value) : charm_time(text, value)) = 0;
    ui_set_text(c->time, P_TEXT, text);
}

/* Saves state, a struct without gaps, unless the flash has it already: saved is what was loaded or saved last. Call it
 * when something is done or paused, when the screen goes off and in on_stop, but not before the saved state is known.
 * op: the last save's operation, 0 at first. Below 0 it failed, and the next call saves again. */
static inline void charm_save(int *op, void *saved, const void *state, int size)
{
    const char *from = state;
    char *to = saved;
    int same = *op >= 0;
    for (int i = 0; i < size; i++) same &= to[i] == from[i];
    if (same) return;
    *op = state_local_save(state, size);
    for (int i = 0; i < size; i++) to[i] = from[i];
}

/* From on_event, for every event: whether the last save failed. */
static inline void charm_saved(int *op, int type, int a, int b)
{
    if (type == EV_DONE && a == *op && b < 0) *op = b;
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

/* From on_event, for every event: what was just tapped, or 0. A swipe that starts on a button isn't a tap on it, though
 * UI_CLICKED still comes. */
static inline int charm_tap(int type, int a, int b)
{
    static int swiped;
    if (type == EV_GESTURE) swiped = 1;
    if (type != EV_UI) return 0;
    if (b == UI_PRESSED) swiped = 0;
    return b == UI_CLICKED && !swiped ? a : 0;
}

/* From on_event: the left button (up: what charm_button_up() gave) or a swipe right. */
static inline int charm_back(int type, int a, int up)
{
    return up == BUTTON_SECONDARY || (type == EV_GESTURE && a == GESTURE_RIGHT);
}

/* Wear's list under its title: a scrolling column of full-width rows. */
static inline int charm_list(const char *title)
{
    int list = ui_create(W_OBJ, UI_ROOT);
    ui_set(list, P_WIDTH, charm_px(CHARM_LIST_WIDTH));
    ui_set(list, P_HEIGHT, charm_px(240));
    ui_align(list, ALIGN_CENTER, 0, 0);
    ui_set(list, P_BG_OPA, 0);
    ui_set(list, P_RADIUS, 0);
    ui_set(list, P_PAD_ALL, 0);
    ui_set(list, P_PAD_TOP, charm_px(29));
    ui_set(list, P_PAD_BOTTOM, charm_px(60));
    ui_set(list, P_PAD_ROW, charm_px(4));
    ui_set(list, P_LAYOUT, LAYOUT_FLEX);
    ui_set(list, P_FLEX_FLOW, FLEX_COLUMN);
    ui_set(list, P_FLEX_CROSS_PLACE, PLACE_CENTER);
    ui_set(list, P_FLEX_TRACK_PLACE, PLACE_CENTER);
    ui_set(list, P_SCROLL_DIR, DIR_VER);
    /* The charm's scroll indicator. Firmware from before it would draw LVGL's bar over the rows. */
    ui_set(list, P_SCROLLBAR_MODE, sys_info(INFO_API_VERSION) >= 110 ? SCROLLBAR_ON : SCROLLBAR_OFF);
    ui_on(list, CHARM_TAP);   /* its rows' taps, by the row's handle */
    int header = ui_create(W_LABEL, list);
    ui_set(header, P_TEXT_FONT, FONT_BODY);
    ui_set(header, P_TEXT_LETTER_SPACE, 1);
    ui_set(header, P_PAD_BOTTOM, charm_px(12));
    ui_set(header, P_MAX_WIDTH, charm_px(CHARM_LIST_WIDTH));
    ui_set(header, P_MAX_HEIGHT, ui_text_height(FONT_BODY, charm_px(CHARM_LIST_WIDTH), "A") + charm_px(12));
    ui_set(header, P_LONG_MODE, LONG_DOTS);
    ui_set_text(header, P_TEXT, title);
    return list;
}

/* ---- Pickers: wheels side by side, and the check under them ---- */

/* The numbers from first to last with two digits, a line each, for a wheel: 3 bytes a number. */
static inline void charm_numbers(char *to, int first, int last)
{
    for (int i = first; i <= last; i++) {
        to = charm_two_digits(to, i);
        *to++ = i < last ? '\n' : 0;
    }
}

/* A wheel x dp from parent's middle, with its unit over it. Its choice is P_SELECTED, and UI_VALUE_CHANGED says it changed. */
static inline int charm_wheel(int parent, int x, const char *unit, const char *options, int font)
{
    int label = charm_label(parent, FONT_BODY, 0);
    ui_align(label, ALIGN_CENTER, charm_px(x), charm_px(-84));
    ui_set(label, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set_text(label, P_TEXT, unit);
    int wheel = ui_create(W_ROLLER, parent);
    ui_set(wheel, P_WIDTH, charm_px(58));
    ui_set(wheel, P_BG_OPA, 0);
    ui_set(wheel, P_TEXT_FONT, font);
    ui_set(wheel, P_TEXT_COLOR, MUSE_CHARM_SURFACE_HIGH);
    ui_style(wheel, PART_SELECTED, P_BG_OPA, 0);
    ui_style(wheel, PART_SELECTED, P_TEXT_FONT, font);
    ui_style(wheel, PART_SELECTED, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set_text(wheel, P_OPTIONS, options);
    ui_set(wheel, P_INFINITE, 1);
    ui_set(wheel, P_VISIBLE_ROWS, 3);
    ui_align(wheel, ALIGN_CENTER, charm_px(x), charm_px(-12));
    ui_on(wheel, UI_VALUE_CHANGED);
    return wheel;
}

/* The check under the wheels, as in Settings' pickers. */
static inline charm_action_t charm_confirm(int parent)
{
    charm_action_t a = charm_icon_action(0, 84, 56, 1);
    ui_set(a.button, P_WIDTH, charm_px(132));
    ui_set_parent(a.button, parent);
    ui_set_text(a.label, P_TEXT, MUSE_CHARM_ICON_CHECK);
    return a;
}

typedef struct {
    int button, pressed, label, height;
} charm_row_style_t;

/* The rows' look, shared: a hundred rows stay small. */
static inline charm_row_style_t charm_row_style(void)
{
    charm_row_style_t s = {ui_style_create(), ui_style_create(), ui_style_create(), charm_px(52)};
    ui_style_set(s.button, P_RADIUS, charm_px(26));
    ui_style_set(s.button, P_BG_COLOR, MUSE_CHARM_SURFACE);
    ui_style_set(s.button, P_PAD_ALL, 0);
    ui_style_set(s.pressed, P_BG_COLOR, MUSE_CHARM_SURFACE_HIGH);
    ui_style_set(s.label, P_TEXT_FONT, FONT_BODY);
    ui_style_set(s.label, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_style_set(s.label, P_TEXT_LETTER_SPACE, 1);
    return s;
}

/* Lower rows, for long lists: 44 dp to see and 48 to touch, the gap between them too. Their list's P_PAD_ROW is 0. */
static inline charm_row_style_t charm_compact_row_style(void)
{
    charm_row_style_t s = charm_row_style();
    s.height = charm_px(48);
    ui_style_set(s.button, P_BORDER_WIDTH, charm_px(2));
    ui_style_set(s.button, P_BORDER_COLOR, MUSE_CHARM_BACKGROUND);
    return s;
}

/* Before the first row of a new group: 16 dp from the row above it, as Wear has between sections. */
static inline void charm_group(int list)
{
    int space = ui_create(W_OBJ, list);
    ui_set(space, P_WIDTH, 1);
    ui_set(space, P_HEIGHT, charm_px(12) - ui_get(list, P_PAD_ROW));   /* the rows have 4 dp between them already */
    ui_set(space, P_BG_OPA, 0);
}

/* Puts a row's text `left` dp in: 14, or 44 after an icon at 14. */
static inline void charm_row_indent(charm_action_t row, int left)
{
    ui_set(row.label, P_WIDTH, charm_px(CHARM_LIST_WIDTH - 14 - left));
    ui_align(row.label, ALIGN_LEFT_MID, charm_px(left), 0);
}

/* Wear's button with its text in up to two lines. */
static inline charm_action_t charm_row(int list, charm_row_style_t style, const char *text)
{
    charm_action_t row = {ui_create(W_BUTTON, list), 0};
    ui_set(row.button, P_WIDTH, charm_px(CHARM_LIST_WIDTH));
    ui_set(row.button, P_HEIGHT, style.height);
    ui_set(row.button, P_SCROLLABLE, 0);
    ui_set(row.button, P_EVENT_BUBBLE, 1);
    ui_style_add(row.button, style.button, PART_MAIN);
    ui_style_add(row.button, style.pressed, STATE_PRESSED);
    row.label = ui_create(W_LABEL, row.button);
    ui_style_add(row.label, style.label, PART_MAIN);
    ui_set(row.label, P_MAX_HEIGHT, ui_text_height(FONT_BODY, charm_px(CHARM_LIST_WIDTH), "A\nA"));
    ui_set(row.label, P_LONG_MODE, LONG_DOTS);
    charm_row_indent(row, 14);
    ui_set_text(row.label, P_TEXT, text);
    return row;
}

/* A second line under a row's first. */
static inline int charm_row_detail(charm_action_t row, const char *text)
{
    int detail = ui_create(W_LABEL, row.button);
    int width = ui_get(row.label, P_WIDTH);
    ui_set(detail, P_TEXT_FONT, FONT_SMALL);
    ui_set(detail, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(detail, P_WIDTH, width);
    ui_set(detail, P_LONG_MODE, LONG_DOTS);
    ui_set(detail, P_MAX_HEIGHT, ui_text_height(FONT_SMALL, width, "A"));
    ui_align(detail, ALIGN_LEFT_MID, charm_px(14), charm_px(11));
    ui_align(row.label, ALIGN_LEFT_MID, charm_px(14), charm_px(-8));
    ui_set_text(detail, P_TEXT, text);
    return detail;
}

/* A switch at a row's end. It shows a state and takes no taps itself: they are the row's, or charm_row_split()'s. */
static inline int charm_row_switch(charm_action_t row, int on)
{
    int s = ui_create(W_SWITCH, row.button);
    ui_set(s, P_CLICKABLE, 0);
    ui_align(s, ALIGN_RIGHT_MID, charm_px(-14), 0);
    ui_set(s, P_CHECKED, on);
    ui_set(row.label, P_WIDTH, charm_px(CHARM_LIST_WIDTH - 14 - 60));
    return s;
}

/* A part of its own at a row's end, 60 dp wide, under what is there: Wear's SplitSwitchButton. Its taps come with its handle. */
static inline int charm_row_split(charm_action_t row, charm_row_style_t style)
{
    int end = ui_create(W_BUTTON, row.button);
    ui_set(end, P_WIDTH, charm_px(60));
    ui_set(end, P_HEIGHT, style.height);
    ui_set(end, P_EVENT_BUBBLE, 1);
    ui_style_add(end, style.button, PART_MAIN);
    ui_style_add(end, style.pressed, STATE_PRESSED);
    ui_align(end, ALIGN_RIGHT_MID, 0, 0);
    ui_set(end, P_INDEX, 0);
    return end;
}

/* An icon at a row's start, and its text after it. */
static inline int charm_row_icon(charm_action_t row, const char *glyph)
{
    int icon = ui_create(W_LABEL, row.button);
    ui_set(icon, P_TEXT_FONT, FONT_ICON);
    ui_set(icon, P_TEXT_COLOR, MUSE_CHARM_PRIMARY);
    ui_align(icon, ALIGN_LEFT_MID, charm_px(14), 0);
    ui_set_text(icon, P_TEXT, glyph);
    charm_row_indent(row, 44);
    return icon;
}

/* A thin slider to drag from 0 to max. Its own knob is as tall as what a finger has to hit, so a dot shows instead. */
typedef struct {
    int bar, dot, width, max;
} charm_seek_t;

static inline charm_seek_t charm_seek_bar(int y, int width, int max)
{
    int track = charm_shape(UI_ROOT, width, 6, 3, MUSE_CHARM_SURFACE);
    ui_align(track, ALIGN_CENTER, 0, charm_px(y));
    int bar = ui_create(W_SLIDER, UI_ROOT);
    ui_set(bar, P_WIDTH, charm_px(width + 22));
    ui_set(bar, P_HEIGHT, charm_px(48));   /* for a finger; 6 of it are the bar */
    ui_set(bar, P_PAD_ALL, charm_px(11));
    ui_set(bar, P_PAD_TOP, charm_px(21));
    ui_set(bar, P_PAD_BOTTOM, charm_px(21));
    ui_set(bar, P_BG_OPA, 0);
    ui_set(bar, P_MAX_VALUE, max);
    ui_style(bar, PART_KNOB, P_BG_OPA, 0);
    ui_align(bar, ALIGN_CENTER, 0, charm_px(y));
    ui_on(bar, UI_PRESSED | UI_VALUE_CHANGED | UI_RELEASED);
    int dot = charm_shape(bar, 16, 16, 8, MUSE_CHARM_ON_SURFACE);
    return (charm_seek_t){bar, dot, width, max};
}

static inline void charm_seek_show(charm_seek_t seek, int value)
{
    ui_set(seek.bar, P_VALUE, value);
    ui_align(seek.dot, ALIGN_LEFT_MID, charm_px(seek.width) * value / seek.max - charm_px(8), 0);
}
