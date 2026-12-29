#include "muse_flashlight.h"

#include <stdatomic.h>
#include <stdint.h>

#include "lvgl.h"

#include "muse_charm_ui.h"
#include "muse_timing.h"

#define UNIT_MS 200           /* Morse's dot: 2.5 flashes a second, under WCAG 2.3.1's limit of three */
#define HINT_UNITS 10
#define WARNING_UNITS 50      /* dimmer, before it goes off */
#define SOS_UNITS 30          /* ...---... without gaps between the letters, and seven dark units */
#define SOS_LIT 0x55ddd5u     /* a bit for each unit, the first one lowest */
#define SOS_TIMES 5           /* it stays on longer: it is for being found */
#define DOT 8                 /* dp */

enum { WHITE, RED, SOS, MODES };
static const struct {
    const char *name;
    uint32_t color;
    int percent;
} LIGHTS[MODES] = {
    [WHITE] = { "White", 0xffffff, 100 },
    [RED] = { "Red", 0xff0000, 10 },
    [SOS] = { "SOS", 0xffffff, 100 },
};

static lv_obj_t *s_light, *s_hint, *s_name, *s_detail, *s_dots;
static lv_timer_t *s_timer;
static int s_mode, s_set;     /* percent, as tapped */
static uint32_t s_at;         /* the last touch or button */
static unsigned s_unit;       /* since then */
static atomic_int s_percent;

int muse_flashlight_percent(void)
{
    return atomic_load(&s_percent);
}

static unsigned units_left(void)
{
    unsigned all = muse_timing_s(MUSE_TIMING_FLASHLIGHT) * 1000 / UNIT_MS * (s_mode == SOS ? SOS_TIMES : 1);
    return all > s_unit ? all - s_unit : 0;
}

static void draw(void)
{
    bool hint = s_unit < HINT_UNITS;   /* SOS waits for it: to be read, and to be left again before it flashes */
    bool lit = hint || s_mode != SOS || (SOS_LIT >> ((s_unit - HINT_UNITS) % SOS_UNITS)) & 1;
    lv_color_t color = lv_color_hex(lit ? LIGHTS[s_mode].color : 0);
    if (!lv_color_eq(lv_obj_get_style_bg_color(s_light, 0), color)) lv_obj_set_style_bg_color(s_light, color, 0);
    lv_obj_set_hidden(s_hint, !hint);
    atomic_store(&s_percent, units_left() > WARNING_UNITS ? s_set : LV_MAX(s_set / 4, 1));
}

static void on_time(lv_timer_t *timer)
{
    (void)timer;
    unsigned unit = lv_tick_elaps(s_at) / UNIT_MS;
    if (unit == s_unit) return;
    s_unit = unit;
    if (units_left()) draw();
    else muse_flashlight_close();
}

static void change(int mode, int percent)
{
    s_mode = mode;
    s_set = percent;
    s_unit = 0;
    s_at = lv_tick_get();
    lv_label_set_text(s_name, LIGHTS[mode].name);
    if (mode == SOS) lv_label_set_text(s_detail, "It calls nobody");
    else lv_label_set_text_fmt(s_detail, "%d %%", percent);
    for (int i = 0; i < MODES; i++) lv_obj_set_style_bg_opa(lv_obj_get_child(s_dots, i), i == mode ? LV_OPA_COVER : LV_OPA_40, 0);
    draw();
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    bool stays = s_mode == SOS || units_left() <= WARNING_UNITS;   /* a tap on the warning only keeps it on */
    change(s_mode, stays ? s_set : s_set == 100 ? 50 : s_set == 50 ? 10 : 100);
}

void muse_flashlight_next(void)
{
    if (!s_light) return;
    int mode = (s_mode + 1) % MODES;
    change(mode, LIGHTS[mode].percent);
}

static void on_swipe(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_LEFT) return;
    lv_indev_wait_release(lv_indev_active());
    muse_flashlight_next();
}

static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow, int gap)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(o, muse_charm_px(gap), 0);
    lv_obj_set_clickable(o, false);
    return o;
}

void muse_flashlight_open(void)
{
    if (s_light) return;
    s_light = lv_obj_create(lv_layer_top());
    lv_obj_move_background(s_light);   /* pairing, an alert, the keypad and the recording sign show over it */
    lv_obj_remove_style_all(s_light);
    lv_obj_set_size(s_light, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(s_light, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s_light, false);
    lv_obj_set_name_static(s_light, "flashlight");
    lv_obj_add_event_cb(s_light, on_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_light, on_swipe, LV_EVENT_GESTURE, NULL);
    muse_charm_on_swipe_right(s_light, muse_flashlight_close);
    s_hint = box(s_light, LV_FLEX_FLOW_COLUMN, 4);
    lv_obj_center(s_hint);
    s_name = muse_charm_label(s_hint, MUSE_CHARM_TITLE, 0x000000, "");
    s_detail = muse_charm_label(s_hint, MUSE_CHARM_LABEL, 0x000000, "");
    s_dots = box(s_hint, LV_FLEX_FLOW_ROW, 4);
    lv_obj_set_style_margin_top(s_dots, muse_charm_px(8), 0);
    for (int i = 0; i < MODES; i++) {
        lv_obj_t *dot = lv_obj_create(s_dots);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, muse_charm_px(DOT), muse_charm_px(DOT));
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_black(), 0);
    }
    s_timer = lv_timer_create(on_time, UNIT_MS / 10, NULL);
    change(WHITE, LIGHTS[WHITE].percent);
}

void muse_flashlight_close(void)
{
    if (!s_light) return;
    atomic_store(&s_percent, 0);
    lv_timer_delete(s_timer);
    lv_obj_delete(s_light);
    s_light = NULL;
}
