/*
 * A bench app for the always-on dim state built on the LVGL API (tools/xiaomuse/hil/test_ambient.py):
 * it asks for the dim state and, on EV_SCREEN 2, restyles its screen with LVGL calls naming
 * lv_screen_active(), as a real app's dim look would. It logs "dim drawn" once they return.
 */
#include "../../../../esp32/components/muse_apps/sdk/gadget.h"
#include "lvgl.h"

GADGET_MANIFEST("{\"api\":\"1.4\",\"name\":\"ambient-lvgl\",\"title\":\"Probe LVGL\"}");

GADGET_EXPORT(on_start) void on_start(void)
{
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_label_set_text(label, "lvgl");
    lv_obj_center(label);
    sys_ambient(1);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    (void)b;
    if (type == EV_SCREEN && a == 2) {
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
        if (lv_obj_get_width(lv_screen_active()) > 0) sys_log("dim drawn");
    }
}
