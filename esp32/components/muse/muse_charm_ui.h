#pragma once

/*
 * Wear OS Material 3's elements, one set for every list on screen
 * (CONFIG_MUSE_CHARM_UI): the list with the time above it and its scroll
 * indicator, the list header, the button (a row), the switch, the radio
 * button and the slider. Sizes, colours and type are Material 3's for Wear OS
 * (androidx wear/compose/compose-material3: its tokens, ButtonDefaults,
 * ListHeader, SwitchButton, RadioButton, Slider, TimeText, ScrollIndicator,
 * and TransformingLazyColumn's spacing), on a panel taken as a large charm
 * 240 dp across. Lists don't shrink or fade their items at the edges.
 */

#include <stdbool.h>

#include "lvgl.h"
#include "muse_charm_move.h"
#include "sdkconfig.h"

#include "../muse_apps/sdk/charm_colors.h"

/* Sizes in dp (ButtonDefaults, FilledTonalButtonTokens). */
#define MUSE_CHARM_BUTTON_H 52
#define MUSE_CHARM_COMPACT_H 32
#define MUSE_CHARM_ICON 24         /* a button's icon */
#define MUSE_CHARM_ICON_LARGE 32   /* an app's */
#define MUSE_CHARM_ICON_SPACING 6
#define MUSE_CHARM_ICON_TOGGLE 48   /* IconToggleButton: its diameter */
#define MUSE_CHARM_INSET_TOP 12     /* the face's time and status icons: clear of a rounded panel's corners */
#define MUSE_CHARM_INSET_SIDE 16

/* Icons: Material Icons' codepoints in the charm icon font (fonts/charm). */
#define MUSE_CHARM_ICON_CALL "\xEE\x82\xB0"
#define MUSE_CHARM_ICON_CALL_END "\xEE\x82\xB1"
#define MUSE_CHARM_ICON_VOLUME_UP "\xEE\x81\x90"
#define MUSE_CHARM_ICON_VOLUME_OFF "\xEE\x81\x8F"
#define MUSE_CHARM_ICON_BRIGHTNESS_6 "\xEE\x8E\xAB"
#define MUSE_CHARM_ICON_HOME_SCREEN "\xEE\x8C\xB4"
#define MUSE_CHARM_ICON_LOCK "\xEE\xA2\x97"
#define MUSE_CHARM_ICON_MIC "\xEE\x80\xA9"
#define MUSE_CHARM_ICON_BATTERY_FULL "\xEE\x86\xA4"
#define MUSE_CHARM_ICON_BLUETOOTH "\xEE\x86\xA7"
#define MUSE_CHARM_ICON_BLUETOOTH_DISABLED "\xEE\x86\xA9"
#define MUSE_CHARM_ICON_WIFI "\xEE\x98\xBE"
#define MUSE_CHARM_ICON_WIFI_OFF "\xEE\x99\x88"
#define MUSE_CHARM_ICON_HOME "\xEE\xA2\x8A"
#define MUSE_CHARM_ICON_INFO "\xEE\xA2\x8E"
#define MUSE_CHARM_ICON_POWER_SETTINGS_NEW "\xEE\xA2\xAC"
#define MUSE_CHARM_ICON_VIDEOCAM "\xEE\x81\x8B"
#define MUSE_CHARM_ICON_DEVELOPER_MODE "\xEE\x86\xB0"
#define MUSE_CHARM_ICON_TOUCH_APP "\xEE\xA4\x93"
#define MUSE_CHARM_ICON_REFRESH "\xEE\x97\x95"
#define MUSE_CHARM_ICON_RESTART_ALT "\xEF\x81\x93"
#define MUSE_CHARM_ICON_EDIT "\xEE\x8F\x89"
#define MUSE_CHARM_ICON_BEDTIME "\xEE\xBD\x84"
#define MUSE_CHARM_ICON_DELETE "\xEE\xA1\xB2"
#define MUSE_CHARM_ICON_PALETTE "\xEE\x90\x8A"
#define MUSE_CHARM_ICON_APPS "\xEE\x97\x83"
#define MUSE_CHARM_ICON_WB_SUNNY "\xEE\x90\xB0"
#define MUSE_CHARM_ICON_BOLT "\xEE\xA8\x8B"
#define MUSE_CHARM_ICON_CHECK "\xEE\x97\x8A"
#define MUSE_CHARM_ICON_CLOSE "\xEE\x97\x8D"
#define MUSE_CHARM_ICON_ADD "\xEE\x85\x85"
#define MUSE_CHARM_ICON_REMOVE "\xEE\x85\x9B"
#define MUSE_CHARM_ICON_BACKSPACE "\xEE\x85\x8A"
#define MUSE_CHARM_ICON_SETTINGS "\xEE\xA2\xB8"
#define MUSE_CHARM_ICON_TIMER "\xEE\x90\xA5"
#define MUSE_CHARM_ICON_MUSIC "\xEE\x90\x85"
#define MUSE_CHARM_ICON_VISIBILITY "\xEE\xA3\xB4"
#define MUSE_CHARM_ICON_VISIBILITY_OFF "\xEE\xA3\xB5"
#define MUSE_CHARM_ICON_KEYBOARD_CAPSLOCK "\xEE\x8C\x98"
#define MUSE_CHARM_ICON_SCHEDULE "\xEE\xA2\xB5"
#define MUSE_CHARM_ICON_WIFI_1_BAR "\xEE\x93\x8A"
#define MUSE_CHARM_ICON_WIFI_2_BAR "\xEE\x93\x99"
#define MUSE_CHARM_ICON_WIFI_ARC_1 "\xEF\xA3\xB1"   /* wifi's inner arc alone, and so on: the status font only */
#define MUSE_CHARM_ICON_WIFI_ARC_2 "\xEF\xA3\xB2"
#define MUSE_CHARM_ICON_WIFI_ARC_3 "\xEF\xA3\xB3"
#define MUSE_CHARM_ICON_PHONELINK_LOCK "\xEE\x83\x9C"
#define MUSE_CHARM_ICON_CLOUD_OFF "\xEE\x8B\x81"
#define MUSE_CHARM_ICON_PLAY_ARROW "\xEE\x80\xB7"
#define MUSE_CHARM_ICON_DOWNLOAD "\xEF\x82\x90"
#define MUSE_CHARM_ICON_STOREFRONT "\xEE\xA8\x92"
#define MUSE_CHARM_ICON_POWER "\xEE\x98\xBC"
#define MUSE_CHARM_ICON_SPEED "\xEE\xA7\xA4"
#define MUSE_CHARM_ICON_BATTERY_SAVER "\xEE\xBF\x9E"
#define MUSE_CHARM_ICON_OPEN_WITH "\xEE\xA2\x9F"

typedef enum {
    MUSE_CHARM_TITLE,       /* TitleMedium: a list's header */
    MUSE_CHARM_LABEL,       /* LabelMedium: a button's label */
    MUSE_CHARM_SECONDARY,   /* LabelSmall: its secondary label */
    MUSE_CHARM_TIME,        /* ArcMedium: the time above a list (digits and ':' only) */
    MUSE_CHARM_SUBTITLE,    /* TitleSmall: a section's header in a list */
    MUSE_CHARM_BODY,        /* BodySmall: a note or explanation under a control */
} muse_charm_text_t;

/* dp in this panel's pixels. */
int muse_charm_px(int dp);
/* That text's font: Roboto Flex at Wear's sizes (fonts/charm), LVGL's
 * Montserrat behind it for symbols. */
const lv_font_t *muse_charm_font(muse_charm_text_t text);
/* Sets label as that text: its font, line height and letter spacing. The
 * caller sets its colour. */
void muse_charm_text(lv_obj_t *label, muse_charm_text_t text);

/* The icons' font (MUSE_CHARM_ICON_*), 24 dp: an app's FONT_ICON. */
const lv_font_t *muse_charm_icon_font(void);
/* The status bar's icons: 18 dp (wifi, its bars, bluetooth, phonelink_lock, power, bolt, cloud_off, volume_off). */
const lv_font_t *muse_charm_status_font(void);
const lv_font_t *muse_charm_battery_font(void);   /* digits and the bolt, inside the top bar's battery */
#if CONFIG_MUSE_CHARM_TAILNET
/* Tailscale's mark: nine dots, the logo's T bright among them. */
lv_obj_t *muse_charm_tailnet_icon(lv_obj_t *parent, int size, uint32_t color);
/* The logo in color, or all nine dots gray. */
void muse_charm_tailnet_icon_set(lv_obj_t *mark, bool logo, uint32_t color);
#endif

/* Wi-Fi signal as iOS draws it: the bars it has over a dim full fan. Levels: 1-3 bars, 0 the dim fan alone (not
 * connected), -1 Wi-Fi off. In font (the icon or status font) and color. */
lv_obj_t *muse_charm_wifi_bars(lv_obj_t *parent, const lv_font_t *font, uint32_t color);
void muse_charm_wifi_bars_set(lv_obj_t *bars, int level);
/* Joining a network, as macOS shows it: one arc lit alone, which a growing step moves out and back in. In the status font. */
void muse_charm_wifi_joining_set(lv_obj_t *bars, uint32_t step);
/* The bars for a signal: 3 from -60 dBm, 2 from -70, else 1. */
int muse_charm_wifi_level(int rssi);
/* An icon (MUSE_CHARM_ICON_*) in its 24 dp box, in color. */
lv_obj_t *muse_charm_icon(lv_obj_t *parent, const char *icon, uint32_t color);
/* An icon toggle button (IconToggleButton, small: 48 dp, its icon 24 dp): CLICKABLE, its icon child 0. */
lv_obj_t *muse_charm_icon_toggle(lv_obj_t *parent, const char *icon);
/* Its icon and whether it's on (Primary) or off (SurfaceContainer). */
void muse_charm_icon_toggle_set(lv_obj_t *button, const char *icon, bool on);
/* An icon button's icon (IconButton's 26 dp; volume_up, volume_off, call, call_end only). */
lv_obj_t *muse_charm_button_icon(lv_obj_t *parent, const char *icon, uint32_t color);
/* The Material icon for one of the standard icons (muse_icons.h). */
const char *muse_charm_icon_for(int muse_icon);

int muse_charm_list_width(void);
/* A scrolling column below the fixed time, with a scroll indicator on the right. */
lv_obj_t *muse_charm_list(lv_obj_t *parent);
/* That indicator, at the right edge of a scrolling column's parent, for as long as the column has something to scroll. It goes
 * with the column. */
void muse_charm_scroll_indicator(lv_obj_t *list, bool on);
bool muse_charm_has_scroll_indicator(lv_obj_t *list);
/* The time in the top bar's font, kept current (muse_charm_top_bar places it). */
lv_obj_t *muse_charm_time(lv_obj_t *parent);
/* Every screen's top bar, as iOS's: the time at the top left and the status bar (muse_status_bar.h) at the top
 * right, both on one line, its y muse_charm_top_bar_mid(). */
void muse_charm_top_bar(lv_obj_t *parent);
int muse_charm_top_bar_mid(void);
/* Slides a screen just shown into place: its children move, over its background, but for the top bar and the scroll
 * indicator (LV_OBJ_FLAG_FLOATING). The widgets are in their places from the start. With something over the screen, or
 * without the memory for its picture, it shows at once. */
#if CONFIG_MUSE_CHARM_UI
void muse_charm_slide_in(lv_obj_t *screen, muse_charm_move_t move);
/* A slide runs: LVGL draws after it. */
bool muse_charm_sliding(void);
/* Draws widgets into pixels, which hold area of the display. As lv_snapshot, which doesn't know the panel's byte order. */
void muse_charm_draw(lv_obj_t *const *objects, int count, lv_draw_buf_t *pixels, const lv_area_t *area);
#else
static inline bool muse_charm_sliding(void) { return false; }
static inline void muse_charm_slide_in(lv_obj_t *screen, muse_charm_move_t move)
{
    (void)screen;
    (void)move;
}
#endif
/* A title where a list's header has it, on a screen that isn't a list. */
lv_obj_t *muse_charm_title(lv_obj_t *parent, const char *text);
/* Where such a screen's content starts: a list's first item's top, under its one-line title. */
int muse_charm_content_top(void);
/* The list's header, its first item after the time: its title, and room for text under that. */
lv_obj_t *muse_charm_header(lv_obj_t *list, const char *title);
/* A section's header in the list (ListSubHeader), start-aligned: put its text in it. */
lv_obj_t *muse_charm_subheader(lv_obj_t *list);
/* A button: the full-width pill, a row of its icon (icon_dp, 0 for none) and
 * labels, with a pressed look and an on look (LV_STATE_CHECKED). The caller
 * adds the icon, the labels and the click. */
lv_obj_t *muse_charm_button(lv_obj_t *list, int icon_dp);
/* A button with one label, its last child: after icon, or centred when that's NULL. Both in color. */
lv_obj_t *muse_charm_text_button(lv_obj_t *list, const char *icon, const char *text, uint32_t color);
/* Whether a button is its screen's one main action: Wear's filled button, Primary, where the others are tonal. */
void muse_charm_main_button(lv_obj_t *button, bool main);
/* CompactButton: a pill as wide as its icon (or NULL) and label, its last child, 48 dp tall to a finger. At the bottom
 * edge of parent, clear of the time. */
lv_obj_t *muse_charm_compact_button(lv_obj_t *parent, const char *icon, const char *text);
/* sw, an lv_switch at the end of button, as SwitchButton's: a tap anywhere on
 * the button turns it, and the button takes the on look while it's on. */
void muse_charm_switch(lv_obj_t *button, lv_obj_t *sw);
/* RadioButton's control at the end of button; muse_charm_radio_set() selects it. */
lv_obj_t *muse_charm_radio(lv_obj_t *button);
void muse_charm_radio_set(lv_obj_t *radio, bool selected);
/* Wear's Slider: the pill with - and + either side of its bar, each tap a
 * step of (hi - lo) / steps; a bar of 8 steps or fewer shows its segments.
 * The bar can be dragged too. Returns the lv_slider holding the value: a tap
 * sends it VALUE_CHANGED then READY; a drag sends VALUE_CHANGED as it moves,
 * then RELEASED. */
lv_obj_t *muse_charm_slider(lv_obj_t *list, int lo, int hi, int value, int steps);
/* A button that can't be used now, in Wear's disabled colours, its labels too. */
void muse_charm_button_enable(lv_obj_t *button, bool enabled);
/* Wear's TimePicker and DatePicker: columns side by side, the options above and below the chosen ones fading out.
 * muse_charm_pickers() is their row; the caller places it and adds the columns, each an lv_roller, and the
 * separators. The row sends LV_EVENT_VALUE_CHANGED with the newly active roller as the parameter. */
lv_obj_t *muse_charm_pickers(lv_obj_t *parent, int height_dp);
lv_obj_t *muse_charm_picker(lv_obj_t *pickers, const char *options, bool repeat);
void muse_charm_picker_separator(lv_obj_t *pickers, const char *text);
void muse_charm_picker_activate(lv_obj_t *picker);
/* A picker's confirm button (EdgeButton, small, as a pill: this glass has no round edge to follow). */
lv_obj_t *muse_charm_confirm_button(lv_obj_t *parent);
/* Wear's AlertDialog, over everything, the lock screen too: a title, what it means, a button that only closes it, and
 * under that another for action (NULL: none). A swipe right closes it as dismiss does. A new one takes the place of the
 * last. on_dismiss may be NULL. Say nothing private in one. LVGL task. */
void muse_charm_alert(const char *title, const char *detail, const char *dismiss, void (*on_dismiss)(void),
                      const char *action, void (*on_action)(void));
void muse_charm_alert_close(void);
/* As its first button: closed, and seen. */
void muse_charm_alert_dismiss(void);
bool muse_charm_alert_shown(void);   /* any task */
/* The battery's level in a ring over a line of status, where an alert goes and closed as one is; a tap closes it too. */
void muse_charm_charging(int pct, const char *status);
#define MUSE_CHARM_CHARGING 0x30d158   /* a battery charging or full: iOS's green */
/* An lv_keyboard with a phone's layout (muse_charm_keys.h) in Wear's tonal keys, done in Primary. Wear has no
 * keyboard element of its own. The caller sizes it; every key grows with it. */
lv_obj_t *muse_charm_keyboard(lv_obj_t *parent);
