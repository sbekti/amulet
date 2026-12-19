#pragma once

/*
 * Wear OS Material 3's elements, one set for every list on screen
 * (CONFIG_MUSE_WATCH_UI): the list with the time above it and its scroll
 * indicator, the list header, the button (a row), the switch, the radio
 * button and the slider. Sizes, colours and type are Material 3's for Wear OS
 * (androidx wear/compose/compose-material3: its tokens, ButtonDefaults,
 * ListHeader, SwitchButton, RadioButton, Slider, TimeText, ScrollIndicator,
 * and TransformingLazyColumn's spacing), on a panel taken as a large watch
 * 240 dp across. Lists don't shrink or fade their items at the edges.
 */

#include <stdbool.h>

#include "lvgl.h"

/* The dark colour scheme (ColorTokens, PaletteTokens). */
#define MUSE_WATCH_BACKGROUND 0x000000
#define MUSE_WATCH_ON_BACKGROUND 0xffffff        /* a list's header */
#define MUSE_WATCH_SURFACE 0x332e3c              /* SurfaceContainer: a button */
#define MUSE_WATCH_SURFACE_HIGH 0x494453         /* SurfaceContainerHigh: a pressed one */
#define MUSE_WATCH_ON_SURFACE 0xf6edff           /* a label */
#define MUSE_WATCH_ON_SURFACE_VARIANT 0xcac4d0   /* a secondary label */
#define MUSE_WATCH_OUTLINE 0x948f9a
#define MUSE_WATCH_PRIMARY 0xe9ddff              /* icons, a control that's on */
#define MUSE_WATCH_PRIMARY_CONTAINER 0x4d3d76    /* a button that's on */
#define MUSE_WATCH_ERROR 0xf2b8b5

/* Sizes in dp (ButtonDefaults, FilledTonalButtonTokens). */
#define MUSE_WATCH_BUTTON_H 52
#define MUSE_WATCH_ICON 24         /* a button's icon */
#define MUSE_WATCH_ICON_LARGE 32   /* an app's */
#define MUSE_WATCH_ICON_SPACING 6

typedef enum {
    MUSE_WATCH_TITLE,       /* TitleMedium: a list's header */
    MUSE_WATCH_LABEL,       /* LabelMedium: a button's label */
    MUSE_WATCH_SECONDARY,   /* LabelSmall: its secondary label */
    MUSE_WATCH_TIME,        /* ArcMedium: the time above a list (digits and ':' only) */
} muse_watch_text_t;

/* dp in this panel's pixels. */
int muse_watch_px(int dp);
/* That text's font: Roboto Flex at Wear's sizes (fonts/watch), LVGL's
 * Montserrat behind it for symbols. */
const lv_font_t *muse_watch_font(muse_watch_text_t text);
/* Sets label as that text: its font, line height and letter spacing. The
 * caller sets its colour. */
void muse_watch_text(lv_obj_t *label, muse_watch_text_t text);

/* A screen's scrolling column, filling parent: the time at its top (it
 * scrolls away with the list), its side margins, the 4 dp between items and
 * room below the last; and on parent, the scroll indicator at the right edge
 * while the list is longer than the screen. */
lv_obj_t *muse_watch_list(lv_obj_t *parent);
/* The list's header, its first item after the time: put its text in it. */
lv_obj_t *muse_watch_header(lv_obj_t *list);
/* A button: the full-width pill, a row of its icon (icon_dp, 0 for none) and
 * labels, with a pressed look and an on look (LV_STATE_CHECKED). The caller
 * adds the icon, the labels and the click. */
lv_obj_t *muse_watch_button(lv_obj_t *list, int icon_dp);
/* sw, an lv_switch at the end of button, as SwitchButton's: a tap anywhere on
 * the button turns it, and the button takes the on look while it's on. */
void muse_watch_switch(lv_obj_t *button, lv_obj_t *sw);
/* RadioButton's control at the end of button; muse_watch_radio_set() selects it. */
lv_obj_t *muse_watch_radio(lv_obj_t *button);
void muse_watch_radio_set(lv_obj_t *radio, bool selected);
/* Wear's Slider: the pill with - and + either side of its bar, each tap a
 * step of (hi - lo) / steps; a bar of 8 steps or fewer shows its segments.
 * The bar can be dragged too. Returns the lv_slider holding the value: a tap
 * sends it VALUE_CHANGED then READY; a drag sends VALUE_CHANGED as it moves,
 * then RELEASED. */
lv_obj_t *muse_watch_slider(lv_obj_t *list, int lo, int hi, int value, int steps);
