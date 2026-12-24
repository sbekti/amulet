/* The charm UI's entrance slide (muse_charm_slide_in) on this LVGL: a screen's content starts off to the side it
 * enters from and comes to rest exactly where it belongs, whatever interrupts it, while the top bar and the scroll
 * indicator stay still. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "../../components/muse/muse_charm_ui.c"

#define SIZE 480
#define SLID 32   /* muse_charm_px(SLIDE) on this panel */

static const muse_board_t BOARD = { .width = SIZE, .height = SIZE };
const muse_board_t *muse_board = &BOARD;

static uint8_t s_draw[SIZE * 64 * 2];
static uint32_t s_now;

bool muse_clock_local(struct tm *out) { *out = (struct tm){ .tm_hour = 9, .tm_min = 41 }; return true; }
bool muse_clock_24h(void) { return true; }
int muse_type_ink_top(const lv_font_t *font, uint32_t letter) { (void)font; (void)letter; return 0; }
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted)
{
    (void)clock_w; (void)muted;
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_align(bar, LV_ALIGN_TOP_RIGHT, 0, mid);
    return bar;
}

static uint32_t now(void) { return s_now; }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; lv_display_flush_ready(d); }

static void run(int ms)
{
    for (; ms > 0; ms -= 10) {
        s_now += 10;
        lv_timer_handler();
    }
}

typedef struct {
    lv_obj_t *screen, *list, *time, *bar, *indicator;
} screen_t;

/* A list as Settings' pages have it, not laid out yet. */
static screen_t screen(int rows)
{
    lv_obj_t *s = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, SIZE, SIZE);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *list = muse_charm_list(s);
    for (int i = 0; i < rows; i++) {
        muse_charm_button(list, 0);
    }
    assert(lv_obj_get_child_count(s) == 4);
    return (screen_t){ s, list, lv_obj_get_child(s, 1), lv_obj_get_child(s, 2), lv_obj_get_child(s, 3) };
}

static lv_area_t at(lv_obj_t *o)
{
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return a;
}

static void assert_moved(lv_obj_t *o, lv_area_t rest, int dx, int dy)
{
    lv_area_t a = at(o);
    assert(a.x1 == rest.x1 + dx && a.y1 == rest.y1 + dy);
}

int main(void)
{
    lv_init();
    lv_tick_set_cb(now);
    lv_display_t *d = lv_display_create(SIZE, SIZE);
    lv_display_set_buffers(d, s_draw, NULL, sizeof s_draw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);

    static const struct { muse_charm_move_t move; int dx, dy; } MOVES[] = {
        { MUSE_CHARM_BACK, -SLID, 0 }, { MUSE_CHARM_OPEN, SLID, 0 }, { MUSE_CHARM_DOWN, 0, -SLID }, { MUSE_CHARM_UP, 0, SLID },
    };
    for (int rows = 1; rows <= 20; rows += 19) {   /* content shorter and longer than the screen */
        for (int i = 0; i < 4; i++) {
            screen_t still = screen(rows);
            lv_obj_update_layout(still.screen);
            lv_area_t list = at(still.list), time = at(still.time), bar = at(still.bar), track = at(still.indicator);
            lv_obj_delete(still.screen);

            screen_t s = screen(rows);
            muse_charm_slide_in(s.screen, MOVES[i].move);
            run(30);   /* its first frame */
            assert_moved(s.list, list, MOVES[i].dx, MOVES[i].dy);
            run(60);   /* on its way */
            int left = LV_ABS(at(s.list).x1 - list.x1) + LV_ABS(at(s.list).y1 - list.y1);
            assert(left > 0 && left < SLID);
            assert_moved(s.time, time, 0, 0);
            assert_moved(s.bar, bar, 0, 0);
            assert_moved(s.indicator, track, 0, 0);
            run(200);
            assert_moved(s.list, list, 0, 0);

            /* Interrupted halfway by one along the other axis. */
            muse_charm_slide_in(s.screen, MOVES[i].move);
            run(100);
            int j = (i + 2) % 4;
            muse_charm_slide_in(s.screen, MOVES[j].move);
            assert_moved(s.list, list, MOVES[j].dx, MOVES[j].dy);
            muse_charm_slide_in(s.screen, MUSE_CHARM_STAY);
            assert_moved(s.list, list, 0, 0);
            run(300);
            assert_moved(s.list, list, 0, 0);

            muse_charm_slide_in(s.screen, MOVES[i].move);
            run(70);
            lv_obj_delete(s.screen);   /* closed halfway */
            run(300);
        }
    }
    printf("ok  in from each side to rest, the top bar still, whatever interrupts it\n");

    screen_t s = screen(20);
    lv_obj_update_layout(s.screen);
    lv_obj_scroll_to_y(s.list, 100, LV_ANIM_OFF);
    muse_charm_slide_in(s.screen, MUSE_CHARM_BACK);
    run(300);
    assert(lv_obj_get_scroll_y(s.list) == 100);
    printf("ok  a list comes back where it was scrolled\n");
    return 0;
}
