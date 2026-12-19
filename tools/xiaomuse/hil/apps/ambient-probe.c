/*
 * A bench app for the always-on dim state (tools/xiaomuse/hil/test_ambient.py). It asks for
 * the dim state and 100 % brightness on start; the talk button toggles that, the second button toggles keep-awake,
 * and Enter asks for the dim state it already has.
 * It logs each EV_SCREEN ("screen N"), each press of its full-screen button ("button T", T its time in ms), and
 * its wishes ("ambient N", "keep_awake N"), for app.logs.
 */
#include "../../../../esp32/components/muse_apps/sdk/gadget.h"

GADGET_MANIFEST("{\"api\":\"1.4\",\"name\":\"ambient-probe\",\"title\":\"Probe\"}");

static int32_t ambient = 1, keep_awake;

/* "name N", N from 0 to 999999. */
static void log_flag(const char *name, int32_t value)
{
    char line[24], digits[8];
    int n = 0, d = 0;
    while (name[n]) { line[n] = name[n]; n++; }
    line[n++] = ' ';
    do digits[d++] = (char)('0' + value % 10); while ((value /= 10) && d < 6);
    while (d) line[n++] = digits[--d];
    line[n] = '\0';
    sys_log(line);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    int32_t button = ui_create(W_BUTTON, UI_ROOT);
    ui_set(button, P_WIDTH, sys_info(INFO_SCREEN_WIDTH));
    ui_set(button, P_HEIGHT, sys_info(INFO_SCREEN_HEIGHT));
    ui_set(button, P_BG_COLOR, 0x101010);
    ui_on(button, UI_CLICKED);
    int32_t label = ui_create(W_LABEL, button);
    ui_set_text(label, P_TEXT, "probe");
    ui_set(label, P_TEXT_FONT, FONT_48);
    ui_align(label, ALIGN_CENTER, 0, 0);
    sys_ambient(ambient);
    sys_brightness(100);
    log_flag("ambient", ambient);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_SCREEN) {
        log_flag("screen", a);
    } else if (type == EV_UI && (b & UI_CLICKED)) {
        log_flag("button", sys_millis() % 1000000);   /* when: the log outlives a run, and wraps */
    } else if (type == EV_BUTTON && b == BTN_DOWN && a == BUTTON_PRIMARY) {
        ambient = !ambient;
        sys_ambient(ambient);
        log_flag("ambient", ambient);
    } else if (type == EV_BUTTON && b == BTN_DOWN && a == BUTTON_ENTER) {
        sys_ambient(ambient);   /* the same again: must change nothing */
        log_flag("ambient again", ambient);
    } else if (type == EV_BUTTON && b == BTN_DOWN && a == BUTTON_SECONDARY) {
        keep_awake = !keep_awake;
        sys_keep_awake(keep_awake);
        log_flag("keep_awake", keep_awake);
    }
}
