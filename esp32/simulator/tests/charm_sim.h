#pragma once
/* A charm's glass and a finger on it, for a harness that shows the firmware's own screens or an app's. The harness says how its time
 * passes: run(). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "muse_board.h"
#include "muse_ui_query.h"

#define SIZE 480

static const muse_board_t BOARD = { .width = SIZE, .height = SIZE, .touch = true };
const muse_board_t *muse_board = &BOARD;
static bool s_reduce_motion;
bool muse_settings_reduce_motion(void) { return s_reduce_motion; }

static uint8_t s_draw[SIZE * 64 * 2];
static uint16_t s_frame[SIZE * SIZE];
static uint32_t s_now;
static lv_point_t s_finger;
static bool s_down;

/* ---- The clock, the panel, the finger ---- */

static uint32_t now_ms(void) { return s_now; }
#ifndef CHARM_SIM_PLATFORM   /* defined by a harness that links src/sim_platform.c, which has it */
int64_t esp_timer_get_time(void) { return s_now * 1000LL; }
#endif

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

#ifndef CHARM_SIM_PLATFORM
size_t muse_sim_strlcpy(char *dst, const char *src, size_t cap) { return (size_t)snprintf(dst, cap, "%s", src); }
#endif

static void glass_on(void)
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
}

/* ---- Working it ---- */

static void run(int ms);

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
