/* The charm UI's scrolling picture (muse_charm_scroll.c) on this LVGL, against a panel that keeps what it is sent: after every
 * step of a finger's flick the panel shows what LVGL would have drawn, whatever changes meanwhile. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../components/muse/muse_charm_scroll.c"

#define SIZE 480
#define ROW 100
#define ROWS 30

static uint16_t s_panel[SIZE][SIZE];
static int s_frames, s_lvgl_px;

static void draw_frame(int x1, int y1, int x2, int y2, int rows,
                       void (*fill)(uint8_t *dst, int stride, int row, int rows, void *arg), void *arg)
{
    assert(x1 >= 0 && y1 >= 0 && x1 < x2 && y1 < y2 && x2 <= SIZE && y2 <= SIZE);
    assert(!((x1 | y1 | x2 | y2) & 1));   /* the panel's windows */
    size_t stride = (x2 - x1) * sizeof(uint16_t);
    uint16_t *piece = malloc(rows * stride);   /* no larger, for the sanitizer */
    for (int y = y1; y < y2; y += rows) {
        int h = LV_MIN(rows, y2 - y);
        fill((uint8_t *)piece, (int)stride, y - y1, h, arg);
        for (int i = 0; i < h; i++) {
            memcpy(&s_panel[y + i][x1], (uint8_t *)piece + i * stride, stride);
        }
    }
    free(piece);
    s_frames++;
}

static muse_board_t s_board = { .width = SIZE, .height = SIZE, .draw_frame = draw_frame };
const muse_board_t *muse_board = &s_board;
int muse_charm_px(int dp) { return 2 * dp; }
bool muse_settings_reduce_motion(void) { return false; }

static uint32_t s_now;
static uint32_t now(void) { return s_now; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) {
        memcpy(&s_panel[y][a->x1], px + (y - a->y1) * w * 2, w * 2);
    }
    s_lvgl_px += lv_area_get_size(a);
    lv_display_flush_ready(d);
}

static lv_point_t s_finger;
static bool s_down;

static void read_finger(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = s_finger;
    data->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* The panel is as LVGL draws the screen from nothing. */
static void assert_panel(void)
{
    static uint16_t fresh[SIZE][SIZE];
    lv_draw_buf_t buf;
    lv_area_t all = { 0, 0, SIZE - 1, SIZE - 1 };
    lv_draw_buf_init(&buf, SIZE, SIZE, LV_COLOR_FORMAT_RGB565_SWAPPED, sizeof fresh[0], fresh, sizeof fresh);
    memset(fresh, 0, sizeof fresh);
    lv_obj_t *layers[] = { lv_screen_active(), lv_layer_top() };
    muse_charm_draw(layers, 2, &buf, &all);
    assert(!memcmp(fresh, s_panel, sizeof fresh));
}

static void run(int ms)
{
    for (; ms > 0; ms -= 15) {
        s_now += 15;
        lv_timer_handler();
        lv_refr_now(NULL);
        assert_panel();
    }
}

/* A finger goes from the middle that far, up if negative, in 90 ms, and lets go. */
static void flick(int by)
{
    s_finger = (lv_point_t){ SIZE / 2, SIZE / 2 - by / 2 };
    s_down = true;
    run(30);
    for (int i = 0; i < 6; i++) {
        s_finger.y += by / 6;
        run(15);
    }
    s_down = false;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    return l;
}

static lv_obj_t *add_row(lv_obj_t *list, int i)
{
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), ROW + i % 3 * 7);
    lv_obj_set_style_radius(row, 40, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x203040 + i * 0x050301), 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xa0a0a0), LV_STATE_PRESSED);
    lv_obj_center(label(row, "A row of the list"));
    return row;
}

/* As muse_charm_list has it: a list that starts under the top bar, and a scroll indicator beside it. */
static lv_obj_t *screen(void)
{
    lv_obj_t *page = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, SIZE, SIZE);
    lv_obj_t *list = lv_obj_create(page);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 384, SIZE - 60);
    lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 9, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    for (int i = 0; i < ROWS; i++) {
        add_row(list, i);
    }
    lv_obj_t *time = label(page, "9:41");
    lv_obj_set_pos(time, 60, 55);   /* over the list's first rows */
    lv_obj_add_flag(time, LV_OBJ_FLAG_FLOATING);
    muse_charm_scroll_picture(list);
    run(30);
    return list;
}

static void assert_scrolls_by_picture(lv_obj_t *list, bool on)
{
    int at = lv_obj_get_scroll_y(list);
    s_frames = s_lvgl_px = 0;
    flick(-240);
    run(60);
    assert(lv_obj_get_scroll_y(list) > at + 100);
    assert(on ? s_frames >= 5 && s_lvgl_px < 2 * SIZE * SIZE : !s_frames);
    run(3000);
}

int main(void)
{
    lv_init();
    lv_tick_set_cb(now);
    lv_display_t *d = lv_display_create(SIZE, SIZE);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565_SWAPPED);
    static uint8_t draw[SIZE * 120 * 2] __attribute__((aligned(64)));
    lv_display_set_buffers(d, draw, NULL, sizeof draw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_finger);

    lv_obj_t *list = screen();
    assert_scrolls_by_picture(list, true);
    flick(-360);   /* again while it still moves, both ways, and past both ends */
    run(90);
    flick(240);
    run(90);
    for (int i = 0; i < 12; i++) {
        flick(i < 8 ? 390 : -390);
        run(i % 3 * 300);
    }
    run(3000);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    flick(-60);
    s_down = true;
    for (int i = 0; i < 40; i++) {
        s_finger.y -= 3;
        run(15);
        if (i == 25) {
            lv_obj_send_event(list, LV_EVENT_SCROLL_END, NULL);   /* an animated scroll's, while the finger moves on */
            s_frames = s_lvgl_px = 0;
        }
    }
    assert(s_frames >= 10 && s_lvgl_px < SIZE * SIZE / 2);
    s_down = false;
    run(3000);
    assert(!s.picture);
    flick(-360);   /* a tap stops it */
    run(60);
    assert(s.picture);
    s_down = true;
    run(45);
    s_down = false;
    run(300);
    assert(!s.picture);
    s_frames = 0;
    lv_obj_scroll_by(list, 0, 50, LV_ANIM_OFF);   /* a place that code sets isn't a scroll */
    run(30);
    assert(!s_frames && !s.picture);
    printf("ok  every step as LVGL draws it, both ways and past the ends\n");

    for (int i = 0; i < 40; i++) {
        flick(i % 4 < 2 ? -300 : 240);
        lv_obj_t *row = lv_obj_get_child(list, i % 5 + lv_obj_get_child_count(list) * lv_obj_get_scroll_y(list) / 3400 % ROWS);
        switch (row ? i % 5 : 0) {
        case 0: lv_obj_move_to_index(add_row(list, i), 3); break;
        case 1: lv_obj_set_style_bg_color(row, lv_color_hex(0xff2010), 0); break;
        case 2: lv_obj_delete(row); break;
        case 3: lv_obj_set_height(row, 55); break;
        case 4: lv_label_set_text(lv_obj_get_child(row, 0), "Changed"); break;
        }
        run(i % 3 * 90);
    }
    run(3000);
    printf("ok  rows that change, come and go while it moves\n");

    flick(-300);
    run(60);
    lv_obj_t *card = add_row(lv_layer_top(), 1);
    lv_obj_center(card);
    run(60);
    lv_obj_delete(card);
    run(3000);
    lv_obj_t *button = add_row(lv_obj_get_parent(list), 2);   /* stays at the bottom, over the list */
    lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_CLICKABLE);
    run(30);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    assert_scrolls_by_picture(list, false);
    lv_obj_delete(button);
    lv_obj_t *page = lv_obj_get_parent(list);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x401020), 0);   /* it shows through the page */
    run(30);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    assert_scrolls_by_picture(list, false);
    lv_obj_set_style_bg_color(page, lv_color_hex(0x104020), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    run(30);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    assert_scrolls_by_picture(list, true);
    lv_obj_set_style_bg_grad_dir(page, LV_GRAD_DIR_VER, 0);
    run(30);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    assert_scrolls_by_picture(list, false);
    printf("ok  under something else, or over more than one color, LVGL draws it\n");

    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    flick(-300);
    lv_obj_delete(lv_obj_get_parent(list));   /* closed as it moves */
    run(300);
    list = screen();
    s_board.draw_frame = NULL;
    assert_scrolls_by_picture(list, false);
    s_board.draw_frame = draw_frame;
    flick(-300);
    run(30);
    lv_display_delete(d);
    printf("ok  closed halfway\n");
    return 0;
}
