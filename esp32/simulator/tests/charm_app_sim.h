/* What a charm app (apps/) needs to run on this LVGL with the firmware's own app widgets (muse_apps_ui.c): a clock, a
 * panel, a finger, and the app calls every app may use. For one harness; it adds the calls its apps need besides. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../components/muse_apps/muse_apps_ui.c"
#include "muse_board.h"
#include "muse_charm_ui.h"
#include "muse_clock.h"
#include "muse_ui_query.h"

#define SIZE 480

static const muse_board_t BOARD = { .width = SIZE, .height = SIZE, .touch = true };
const muse_board_t *muse_board = &BOARD;

static uint8_t s_draw[SIZE * 64 * 2];
static uint16_t s_frame[SIZE * SIZE];
static uint32_t s_now;
static lv_obj_t *s_root;
static lv_point_t s_finger;
static bool s_down;

/* ---- The clock, the panel, the finger ---- */

static uint32_t now_ms(void) { return s_now; }
int64_t esp_timer_get_time(void) { return s_now * 1000LL; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++, px += w * 2) {
        memcpy(&s_frame[y * SIZE + a->x1], px, (size_t)w * 2);
    }
    lv_display_flush_ready(d);
}

static void read_finger(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = s_finger;
    data->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* ---- What the widgets stand on ---- */

size_t muse_sim_strlcpy(char *dst, const char *src, size_t cap) { return (size_t)snprintf(dst, cap, "%s", src); }
bool muse_clock_local(struct tm *out) { (void)out; return false; }
bool muse_clock_24h(void) { return true; }
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted) { (void)mid; (void)clock_w; (void)muted; return lv_obj_create(parent); }
void muse_app_view_lock(void) {}
void muse_app_view_unlock(void) {}
lv_obj_t *muse_app_view_root(void) { return s_root; }
void muse_app_view_size(int *w, int *h, bool *round) { *w = *h = SIZE; *round = false; }
unsigned muse_app_view_buttons_present(void) { return 0; }
void muse_app_view_set_nav(muse_app_view_nav_fn fn) { (void)fn; }
muse_link_state_t muse_link_state(void) { return (muse_link_state_t)0; }
void muse_apps_ui_lock(void) {}
int32_t muse_apps_vm_path(const char *p, char *out, size_t cap) { (void)p, (void)out, (void)cap; return GADGET_ERR_ARG; }
bool muse_apps_vm_file_read(const char *p, size_t max, int ms, uint8_t **out, size_t *len, char *err, size_t cap)
{
    (void)p, (void)max, (void)ms, (void)out, (void)len, (void)err, (void)cap;
    return false;
}
int32_t muse_apps_store_file_load(const char *n, size_t max, uint8_t **out, size_t *len)
{
    (void)n, (void)max, (void)out, (void)len;
    return GADGET_ERR_ARG;
}
int32_t muse_apps_gadget_path(const char *p, char *n, size_t cap) { (void)p, (void)n, (void)cap; return GADGET_ERR_ARG; }
void muse_apps_lvgl_release(lv_obj_t *root) { (void)root; }
void muse_apps_lvgl_object_gone(int32_t handle) { (void)handle; }
#ifndef CHARM_APP_CANVAS   /* an app that draws links muse_apps_canvas.c */
int32_t muse_apps_canvas_size(lv_obj_t *o, void **e, bool w, int32_t px) { (void)o, (void)e, (void)w, (void)px; return -1; }
int32_t muse_apps_canvas_resize(lv_obj_t *o, void **e, int32_t w, int32_t h) { (void)o, (void)e, (void)w, (void)h; return -1; }
int32_t muse_apps_canvas_get_size(void *e, bool w) { (void)e, (void)w; return 0; }
void muse_apps_canvas_free(void *e) { (void)e; }
#endif
esp_pthread_cfg_t esp_pthread_get_default_config(void) { return (esp_pthread_cfg_t){0}; }
esp_err_t esp_pthread_get_cfg(esp_pthread_cfg_t *cfg) { (void)cfg; return ESP_FAIL; }
esp_err_t esp_pthread_set_cfg(const esp_pthread_cfg_t *cfg) { (void)cfg; return ESP_OK; }
void *heap_caps_malloc(size_t size, uint32_t caps) { (void)caps; return malloc(size); }
void *heap_caps_calloc(size_t n, size_t size, uint32_t caps) { (void)caps; return calloc(n, size); }
void *heap_caps_aligned_alloc(size_t to, size_t size, uint32_t caps)
{
    (void)caps;
    return aligned_alloc(to, (size + to - 1) / to * to);
}
void heap_caps_free(void *p) { free(p); }
void esp_log_write(esp_log_level_t l, const char *tag, const char *format, ...) { (void)l, (void)tag, (void)format; }

static size_t s_charged;   /* what the firmware counts against the app */
bool muse_apps_charge(size_t bytes) { s_charged += bytes; return true; }
void muse_apps_uncharge(size_t bytes) { s_charged -= bytes; }
void *muse_apps_alloc(size_t bytes) { return malloc(bytes); }
void *muse_apps_calloc(size_t n, size_t size) { return calloc(n, size); }
void muse_apps_free(void *p) { free(p); }

/* ---- The app's calls ---- */

static struct { int type, a, b; } s_queue[64];
static int s_event_count, s_timers[9];   /* each repeating one's period */
static uint32_t s_once[9];               /* when each of the others is due */
static bool s_exited;

bool muse_apps_post(int type, int a, int b)
{
    assert(s_event_count < 64);
    s_queue[s_event_count].type = type;
    s_queue[s_event_count].a = a;
    s_queue[s_event_count++].b = b;
    return true;
}

static bool s_clock_24h = true;
int32_t sys_info(int32_t key)
{
    if (key == GADGET_INFO_API_VERSION) return MUSE_APPS_API_MAJOR * 100 + MUSE_APPS_API_MINOR;
    return key == GADGET_INFO_SCREEN_WIDTH || key == GADGET_INFO_SCREEN_HEIGHT ? SIZE : key == GADGET_INFO_CLOCK_24H && s_clock_24h;
}
int32_t sys_millis(void) { return (int32_t)s_now; }
int32_t sys_timer(int32_t id, int32_t ms, int32_t repeat)
{
    assert(id >= 1 && id <= 8 && ms > 0);
    s_timers[id] = repeat ? ms : 0;
    s_once[id] = repeat ? 0 : s_now + (uint32_t)ms;
    return 0;
}
int32_t sys_timer_stop(int32_t id) { s_timers[id] = 0; s_once[id] = 0; return 0; }
void sys_exit(void) { s_exited = true; }
int32_t ui_create(int32_t type, int32_t parent) { return gadget_ui_create(NULL, type, parent); }
int32_t ui_clean(int32_t obj) { return gadget_ui_clean(NULL, obj); }
int32_t ui_set(int32_t obj, int32_t prop, int32_t value)
{
    int32_t r = gadget_ui_set(NULL, obj, prop, value);
    if (r) fprintf(stderr, "ui_set property %d to %d: %d\n", (int)prop, (int)value, (int)r);
    assert(!r);
    return r;
}
int32_t ui_chart_series(int32_t o, int32_t color) { return gadget_ui_chart_series(NULL, o, color); }
int32_t ui_chart_set(int32_t o, int32_t s, const void *v, int32_t n) { assert(!gadget_ui_chart_set(NULL, o, s, v, (uint32_t)n)); return 0; }
int32_t ui_get(int32_t obj, int32_t prop) { return gadget_ui_get(NULL, obj, prop); }
int32_t ui_set_text(int32_t obj, int32_t prop, const char *t) { assert(!gadget_ui_set_text(NULL, obj, prop, t)); return 0; }
int32_t ui_on(int32_t obj, int32_t events) { return gadget_ui_on(NULL, obj, events); }
int32_t ui_align(int32_t o, int32_t a, int32_t x, int32_t y) { return gadget_ui_align(NULL, o, a, x, y); }
int32_t ui_set_parent(int32_t obj, int32_t parent) { assert(!gadget_ui_set_parent(NULL, obj, parent)); return 0; }
int32_t ui_scroll_to(int32_t o, int32_t x, int32_t y, int32_t anim) { return gadget_ui_scroll_to(NULL, o, x, y, anim); }
int32_t ui_scroll_to_view(int32_t obj, int32_t animate) { return gadget_ui_scroll_to_view(NULL, obj, animate); }
int32_t ui_text_height(int32_t font, int32_t w, const char *t) { return gadget_ui_text_height(NULL, font, w, t); }
int32_t ui_style(int32_t o, int32_t s, int32_t p, int32_t v) { assert(!gadget_ui_style(NULL, o, s, p, v)); return 0; }
int32_t ui_style_create(void) { return gadget_ui_style_create(NULL); }
int32_t ui_style_set(int32_t s, int32_t p, int32_t v) { assert(!gadget_ui_style_set(NULL, s, p, v)); return 0; }
int32_t ui_style_add(int32_t o, int32_t s, int32_t sel) { assert(!gadget_ui_style_add(NULL, o, s, sel)); return 0; }

/* ---- Working it: the harness says how an event and the time passing reach its app ---- */

static void app_event(int type, int a, int b);
static void app_passes(int ms);

static void on_gesture(lv_event_t *e)   /* as muse_app_view.c's */
{
    (void)e;
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    muse_apps_post(GADGET_EV_GESTURE, dir == LV_DIR_LEFT ? GADGET_GESTURE_LEFT : dir == LV_DIR_RIGHT ? GADGET_GESTURE_RIGHT :
                                      dir == LV_DIR_TOP ? GADGET_GESTURE_UP : GADGET_GESTURE_DOWN, 0);
}

static void run(int ms)
{
    for (; ms > 0; ms -= 10) {
        s_now += 10;
        lv_timer_handler();
        app_passes(10);
        for (int id = 1; id <= 8; id++) {
            if (s_once[id] ? s_now >= s_once[id] : s_timers[id] && s_now % s_timers[id] == 0) {
                s_once[id] = 0;
                muse_apps_post(GADGET_EV_TIMER, id, 0);
            }
        }
        for (int i = 0; i < s_event_count; i++) app_event(s_queue[i].type, s_queue[i].a, s_queue[i].b);
        s_event_count = 0;
    }
}

static bool shows(const char *text)
{
    char selector[160];
    int x, y;
    snprintf(selector, sizeof(selector), "text=%s", text);
    return muse_ui_query_point(selector, &x, &y);
}
static void see(const char *text)
{
    if (!shows(text)) {
        fprintf(stderr, "not on the screen: %s\n", text);
        muse_ui_query_print("");
        abort();
    }
}
static void press(int x, int y, int x2, int y2)
{
    s_finger = (lv_point_t){ x, y };
    s_down = true;
    run(40);
    for (int i = 1; i <= 8 && (x != x2 || y != y2); i++) {
        s_finger = (lv_point_t){ x + (x2 - x) * i / 8, y + (y2 - y) * i / 8 };
        run(20);
    }
    run(40);   /* long enough for LVGL to see where it ended */
    s_down = false;
    run(600);
}
static void tap(const char *text)
{
    char selector[160];
    int x, y;
    see(text);
    snprintf(selector, sizeof(selector), "text=%s", text);
    assert(muse_ui_query_point(selector, &x, &y));
    press(x, y, x, y);
}
static void key(int button)
{
    muse_apps_post(GADGET_EV_BUTTON, button, GADGET_BTN_DOWN);
    muse_apps_post(GADGET_EV_BUTTON, button, GADGET_BTN_UP);
    run(200);
}

/* The view an app opens on, as muse_app_view.c makes it. */
static void view_open(void)
{
    lv_init();
    lv_tick_set_cb(now_ms);
    lv_display_t *d = lv_display_create(SIZE, SIZE);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_draw, NULL, sizeof s_draw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, read_finger);
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, SIZE, SIZE);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s_root, lv_color_white(), 0);
    lv_obj_set_scrollable(s_root, false);
    lv_obj_set_gesture_bubble(s_root, false);
    lv_obj_set_clickable(s_root, true);
    lv_obj_add_event_cb(s_root, on_gesture, LV_EVENT_GESTURE, NULL);
    muse_apps_ui_start();
}

static void view_close(void)
{
    muse_apps_ui_stop();
    assert(!s_charged);
    lv_obj_delete(s_root);
    lv_deinit();
}

/* The screen to a PPM. */
static void view_draw(const char *path)
{
    lv_refr_now(NULL);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", SIZE, SIZE);
    for (int i = 0; i < SIZE * SIZE; i++) {
        uint16_t c = s_frame[i];
        uint8_t rgb[3] = { (uint8_t)((c >> 11) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* The same, then >ui? on stdin (tools/amulet/test_ui.py). */
static void view_answer(const char *path)
{
    view_draw(path);
    char command[256];
    while (fgets(command, sizeof(command), stdin)) {
        command[strcspn(command, "\r\n")] = 0;
        assert(!strncmp(command, ">ui?", 4));
        muse_ui_query_print(command + 4);
    }
}
