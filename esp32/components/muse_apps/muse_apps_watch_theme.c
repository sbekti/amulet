/*
 * Apps' widgets in Wear's colours and shapes (CONFIG_MUSE_WATCH_UI): a child of the display's theme that,
 * for the objects an app makes under its view, adds Wear Material 3's styles over LVGL's defaults. They
 * are theme styles: an app's own colours and sizes still win, and they don't use up its styles per object.
 */

#include "sdkconfig.h"

#if CONFIG_MUSE_WATCH_UI

#include "lvgl.h"
#include "muse_app_view.h"
#include "muse_apps_ui_priv.h"
#include "muse_watch_ui.h"
#include "src/themes/lv_theme_private.h"   /* a child theme copies its parent (LVGL's docs) */

static lv_theme_t s_theme;
static lv_style_t s_surface, s_button, s_pressed, s_track, s_primary, s_arc_track, s_arc_primary, s_knob, s_outlined,
    s_switch_knob, s_switch_knob_on, s_check_on;

static lv_color_t hex(uint32_t c)
{
    return lv_color_hex(c);
}

static void styles_init(void)
{
    lv_style_init(&s_surface);   /* containers, fields, lists: SurfaceContainer */
    lv_style_set_bg_color(&s_surface, hex(MUSE_WATCH_SURFACE));
    lv_style_set_border_width(&s_surface, 0);
    lv_style_set_text_color(&s_surface, hex(MUSE_WATCH_ON_SURFACE));

    lv_style_init(&s_button);   /* Button: filled Primary, a pill */
    lv_style_set_bg_color(&s_button, hex(MUSE_WATCH_PRIMARY));
    lv_style_set_text_color(&s_button, hex(MUSE_WATCH_ON_PRIMARY));
    lv_style_set_radius(&s_button, LV_RADIUS_CIRCLE);
    lv_style_set_shadow_width(&s_button, 0);
    lv_style_init(&s_pressed);
    lv_style_set_bg_color(&s_pressed, lv_color_darken(hex(MUSE_WATCH_PRIMARY), LV_OPA_20));

    lv_style_init(&s_track);   /* bars and sliders: a SurfaceContainer track, a Primary indicator */
    lv_style_set_bg_color(&s_track, hex(MUSE_WATCH_SURFACE));
    lv_style_set_bg_opa(&s_track, LV_OPA_COVER);
    lv_style_init(&s_primary);
    lv_style_set_bg_color(&s_primary, hex(MUSE_WATCH_PRIMARY));
    lv_style_init(&s_knob);
    lv_style_set_bg_color(&s_knob, hex(MUSE_WATCH_ON_SURFACE));

    lv_style_init(&s_arc_track);   /* arcs and spinners, the same as an arc */
    lv_style_set_arc_color(&s_arc_track, hex(MUSE_WATCH_SURFACE));
    lv_style_init(&s_arc_primary);
    lv_style_set_arc_color(&s_arc_primary, hex(MUSE_WATCH_PRIMARY));

    lv_style_init(&s_outlined);   /* a switch's track and a checkbox's box while off: Outline, 2 dp */
    lv_style_set_bg_color(&s_outlined, hex(MUSE_WATCH_SURFACE));
    lv_style_set_border_color(&s_outlined, hex(MUSE_WATCH_OUTLINE));
    lv_style_set_border_width(&s_outlined, muse_watch_px(2));
    lv_style_init(&s_switch_knob);
    lv_style_set_bg_color(&s_switch_knob, hex(MUSE_WATCH_OUTLINE));
    lv_style_init(&s_switch_knob_on);
    lv_style_set_bg_color(&s_switch_knob_on, hex(MUSE_WATCH_ON_PRIMARY));
    lv_style_init(&s_check_on);   /* on: Primary, its check OnPrimary */
    lv_style_set_bg_color(&s_check_on, hex(MUSE_WATCH_PRIMARY));
    lv_style_set_border_color(&s_check_on, hex(MUSE_WATCH_PRIMARY));
    lv_style_set_text_color(&s_check_on, hex(MUSE_WATCH_ON_PRIMARY));
}

static bool in_app(const lv_obj_t *obj)
{
    lv_obj_t *root = muse_app_view_root();
    for (lv_obj_t *p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
        if (p == root) {
            return true;
        }
    }
    return false;
}

static void apply(lv_theme_t *theme, lv_obj_t *obj)
{
    (void)theme;
    if (!in_app(obj)) {
        return;
    }
    if (lv_obj_check_type(obj, &lv_button_class)) {
        lv_obj_add_style(obj, &s_button, 0);
        lv_obj_add_style(obj, &s_pressed, LV_STATE_PRESSED);
    } else if (lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_bar_class)) {
        lv_obj_add_style(obj, &s_track, LV_PART_MAIN);
        lv_obj_add_style(obj, &s_primary, LV_PART_INDICATOR);
        lv_obj_add_style(obj, &s_knob, LV_PART_KNOB);
    } else if (lv_obj_check_type(obj, &lv_arc_class) || lv_obj_check_type(obj, &lv_spinner_class)) {
        lv_obj_add_style(obj, &s_arc_track, LV_PART_MAIN);
        lv_obj_add_style(obj, &s_arc_primary, LV_PART_INDICATOR);
        lv_obj_add_style(obj, &s_primary, LV_PART_KNOB);
    } else if (lv_obj_check_type(obj, &lv_switch_class)) {
        lv_obj_add_style(obj, &s_outlined, LV_PART_MAIN);
        lv_obj_add_style(obj, &s_primary, LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_style(obj, &s_switch_knob, LV_PART_KNOB);
        lv_obj_add_style(obj, &s_switch_knob_on, LV_PART_KNOB | LV_STATE_CHECKED);
    } else if (lv_obj_check_type(obj, &lv_checkbox_class)) {
        lv_obj_add_style(obj, &s_outlined, LV_PART_INDICATOR);
        lv_obj_add_style(obj, &s_check_on, LV_PART_INDICATOR | LV_STATE_CHECKED);
    } else if (lv_obj_check_type(obj, &lv_obj_class) || lv_obj_check_type(obj, &lv_textarea_class) ||
               lv_obj_check_type(obj, &lv_dropdown_class) || lv_obj_check_type(obj, &lv_roller_class) ||
               lv_obj_check_type(obj, &lv_chart_class) || lv_obj_check_type(obj, &lv_table_class)) {
        lv_obj_add_style(obj, &s_surface, LV_PART_MAIN);
    }
}

void muse_apps_watch_theme_install(void)
{
    lv_display_t *display = lv_display_get_default();
    lv_theme_t *parent = display ? lv_display_get_theme(display) : NULL;
    if (!parent || parent == &s_theme) {
        return;
    }
    styles_init();
    s_theme = *parent;
    lv_theme_set_parent(&s_theme, parent);
    lv_theme_set_apply_cb(&s_theme, apply);
    lv_display_set_theme(display, &s_theme);
}

#endif
