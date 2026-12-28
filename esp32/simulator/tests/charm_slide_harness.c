/* The charm UI's entrance slide (muse_charm_slide_in) on this LVGL, against a panel that keeps what it is sent: a screen
 * comes in from the side it enters from and ends as LVGL draws it, whatever interrupts it, while the top bar stays still. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "../../components/muse/muse_charm_slide.c"

#define SIZE 480
#define SLID 32   /* muse_charm_px(DISTANCE) on this panel */

static uint16_t s_panel[SIZE][SIZE], s_rest[SIZE][SIZE];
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
static bool s_reduce_motion;
bool muse_settings_reduce_motion(void) { return s_reduce_motion; }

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

static void run(int ms)
{
    for (; ms > 0; ms -= 10) {
        s_now += 10;
        lv_timer_handler();
    }
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    return o;
}

/* Odd edges, as centered text has, and close enough to the bar to pass under it, as in Quick Settings. */
enum { X = 61, Y = 71, W = 357, H = 409, BAR_X = 20, BAR_Y = 10, BAR_W = 100, BAR_H = 50 };

/* What stays still at the top, what moves below it, to the bottom edge. A faded widget, which LVGL draws in a layer. */
static lv_obj_t *screen(void)
{
    lv_obj_t *parent = box(lv_screen_active(), 0, 0, SIZE, SIZE, 0x102030);
    lv_obj_t *list = box(parent, X, Y, W, H, 0x8040c0);
    for (int i = 0; i < 6; i++) {
        box(list, 7 + i * 50, i * 60, 31, 45, 0x20ff10 + i * 0x101030);
    }
    lv_obj_t *faded = box(list, 100, 180, 90, 90, 0xff8000);   /* within one of the bands LVGL draws */
    lv_obj_set_style_opa_layered(faded, LV_OPA_50, 0);
    box(faded, 10, 10, 30, 30, 0xffffff);
    lv_obj_add_flag(box(parent, BAR_X, BAR_Y, BAR_W, BAR_H, 0xffffff), LV_OBJ_FLAG_FLOATING);
    return parent;
}

/* The panel shows the screen at rest but for what moves, that much away. */
static void assert_away(int dx, int dy)
{
    uint16_t background = s_rest[SIZE - 1][0];
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int from_x = x - dx, from_y = y - dy;
            bool moving = from_x >= X && from_x < X + W && from_y >= Y && from_y < Y + H;
            bool bar = x >= BAR_X && x < BAR_X + BAR_W && y >= BAR_Y && y < BAR_Y + BAR_H;
            bool left = x >= X && x < X + W && y >= Y && y < Y + H;
            assert(s_panel[y][x] == (bar ? s_rest[y][x] : moving ? s_rest[from_y][from_x] : left ? background : s_rest[y][x]));
        }
    }
}

static void assert_held(bool held)
{
    assert(muse_charm_sliding() == held && !s.picture == !held);
}

static void slide(lv_obj_t *o, muse_charm_move_t move)
{
    muse_charm_slide_in(o, move);
    assert(muse_charm_sliding() == (move != MUSE_CHARM_STAY));
    s_frames = s_lvgl_px = 0;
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

    lv_obj_t *o = screen();
    run(50);
    memcpy(s_rest, s_panel, sizeof s_rest);   /* as LVGL draws it */
    assert(s_rest[10][20] != s_rest[Y][X] && s_rest[Y][X] != s_rest[SIZE - 1][0]);

    static const struct { muse_charm_move_t move; int x, y; } MOVES[] = {
        { MUSE_CHARM_BACK, -1, 0 }, { MUSE_CHARM_OPEN, 1, 0 }, { MUSE_CHARM_DOWN, 0, -1 }, { MUSE_CHARM_UP, 0, 1 },
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_delete(o);
        memset(s_panel, 0x5a, sizeof s_panel);   /* another screen */
        o = screen();
        lv_obj_invalidate(lv_screen_active());
        slide(o, MOVES[i].move);
        int last = SLID + 1, frames = 0;
        for (int t = 0; t < 400; t += 10) {
            run(10);
            if (s_frames == frames) {
                continue;
            }
            frames = s_frames;
            int away = LV_ABS(s.dx) + LV_ABS(s.dy);
            assert(away < last && (frames > 1 || away > SLID / 2));
            assert_away(MOVES[i].x * away, MOVES[i].y * away);
            last = away;
        }
        assert_held(false);
        assert(frames >= 5 && last == 0 && !s_lvgl_px);   /* LVGL had nothing left to draw */
        assert(!memcmp(s_panel, s_rest, sizeof s_rest));

        /* Another one replaces it, along the other axis; none at all leaves the screen at rest. */
        slide(o, MOVES[i].move);
        run(60);
        assert_held(true);
        slide(o, MOVES[(i + 2) % 4].move);
        run(60);
        assert_held(true);
        slide(o, MUSE_CHARM_STAY);
        assert_held(false);
        run(50);
        assert(!memcmp(s_panel, s_rest, sizeof s_rest));

        slide(o, MOVES[i].move);
        run(60);
        lv_obj_delete(o);   /* closed halfway */
        assert_held(false);
        o = screen();
        run(50);
        assert(!memcmp(s_panel, s_rest, sizeof s_rest));
    }
    printf("ok  in from each side to rest, the top bar still, whatever interrupts it\n");

    slide(o, MUSE_CHARM_OPEN);
    run(60);
    lv_obj_t *bar = lv_obj_get_child(o, 1);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xff0000), 0);
    assert(s_panel[30][30] == s_rest[30][30] && !s_lvgl_px);
    run(300);
    assert(s_panel[30][30] != s_rest[30][30] && s_lvgl_px && s_lvgl_px < 20000);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xffffff), 0);
    run(50);
    printf("ok  what changes meanwhile shows after it\n");

    /* Two in a row, as when a page of Settings opens from elsewhere: only the last one is drawn. */
    lv_obj_t *under = o;
    slide(under, MUSE_CHARM_OPEN);
    o = screen();
    slide(o, MUSE_CHARM_OPEN);
    run(20);
    assert(s_frames == 1);
    run(300);
    assert(!memcmp(s_panel, s_rest, sizeof s_rest));

    s_reduce_motion = true;
    muse_charm_slide_in(o, MUSE_CHARM_OPEN);
    assert_held(false);
    s_reduce_motion = false;

    /* Under something else, hidden, without a direct way to the panel: it only shows. */
    slide(under, MUSE_CHARM_OPEN);
    run(50);
    assert(!s_frames && !muse_charm_sliding());
    lv_obj_t *card = box(lv_layer_top(), 100, 100, 50, 50, 0xffff00);
    run(50);
    slide(o, MUSE_CHARM_OPEN);
    run(50);
    assert(!s_frames && !muse_charm_sliding());
    lv_obj_delete(card);
    run(50);
    slide(o, MUSE_CHARM_OPEN);
    run(60);
    assert_held(true);
    card = box(lv_layer_top(), 100, 100, 50, 50, 0xffff00);   /* the lock, halfway */
    lv_refr_now(NULL);
    run(50);
    assert_held(false);
    assert(s_panel[120][120] == lv_color_swap_16(lv_color_to_u16(lv_color_hex(0xffff00))));
    lv_obj_delete(card);
    run(50);
    assert(!memcmp(s_panel, s_rest, sizeof s_rest));
    s_board.draw_frame = NULL;
    lv_obj_invalidate(o);
    slide(o, MUSE_CHARM_OPEN);
    run(50);
    assert(!s_frames && !muse_charm_sliding() && s_lvgl_px);
    assert(!memcmp(s_panel, s_rest, sizeof s_rest));
    printf("ok  a covered screen comes without a slide\n");

    /* An app's only widget, thinner than the way it comes, at each edge. */
    s_board.draw_frame = draw_frame;
    for (int i = 0; i < 4; i++) {
        for (int edge = 0; edge < 2; edge++) {
            lv_obj_t *app = box(lv_screen_active(), 0, 0, SIZE, SIZE, 0);
            box(app, edge ? SIZE - 9 : 0, edge ? SIZE - 9 : 0, 9, 9, 0x00ff00);
            slide(app, MOVES[i].move);
            run(400);
            int at = edge ? SIZE - 5 : 4;
            assert(s_frames >= 5 && s_panel[at][at] && !s_panel[at][SIZE / 2] && !s_panel[SIZE / 2][at]);
            lv_obj_delete(app);
        }
    }
    printf("ok  a widget at the edge\n");

    slide(o, MUSE_CHARM_OPEN);
    lv_display_delete(d);   /* its screens go with it, and the slide */
    assert(!muse_charm_sliding());
    return 0;
}
