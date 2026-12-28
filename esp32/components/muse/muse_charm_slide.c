/* How a screen comes in (muse_charm_slide_in). A slide only moves a picture that stays the same, so the screen is drawn
 * once, and each step sends that picture straight to the panel, further along. LVGL would fill and draw it all again. */
#include "muse_charm_ui.h"

#include <string.h>

#include "muse_board.h"
#include "muse_settings.h"
#include "muse_ui.h"

#include "src/core/lv_obj_draw_private.h"     /* a widget's extra draw size */
#include "src/core/lv_refr_private.h"         /* what is left to draw */
#include "src/display/lv_display_private.h"   /* drawing elsewhere than on the display */
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_anim_private.h"
#include "src/misc/lv_area_private.h"

#define DISTANCE 16   /* from how far it comes */
#define SLIDE_MS 150
#define PIECE_ROWS 8
#define STILL_MAX 4   /* the time, the status icons, the scroll indicator, a title over them */
#define HOLD_MS 60000   /* longer than any slide */

typedef struct {
    lv_draw_buf_t *picture;     /* the whole display as the screen will leave it */
    lv_area_t content, path;    /* what moves, where it will be; all that it crosses, on even pixels */
    lv_area_t still[STILL_MAX]; /* what stays, over that */
    int still_count;
    int32_t dx, dy;             /* how far the content is from its place */
    uint16_t background;
    bool upright, sent;         /* it moves up or down; the display shows it */
} slide_t;

static slide_t s;
static lv_obj_t *s_screen;   /* sliding, or about to */

void muse_charm_draw(lv_obj_t *const *objects, int count, lv_draw_buf_t *pixels, const lv_area_t *area)
{
    lv_display_t *display = lv_obj_get_display(objects[0]), *refreshing = lv_refr_get_disp_refreshing();
    lv_layer_t layer, *layers = display->layer_head;
    lv_layer_init(&layer);
    layer.display = display;
    layer.draw_buf = pixels;
    layer.color_format = pixels->header.cf;
    layer.buf_area = layer._clip_area = layer.phy_clip_area = *area;
    display->layer_head = &layer;   /* a turned or faded widget adds its own after it */
    lv_refr_set_disp_refreshing(display);
    for (int i = 0; i < count; i++) {
        lv_obj_redraw(&layer, objects[i]);
    }
    layer.all_tasks_added = true;
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    display->layer_head = layers;
    lv_refr_set_disp_refreshing(refreshing);
}

/* ---- One step to the panel ---- */

static void fill(uint16_t *line, int32_t from, int32_t to)
{
    for (; from < to; from++) {
        line[from] = s.background;
    }
}

static void copy(uint16_t *line, int32_t from, int32_t to, int32_t x, int32_t y)
{
    memcpy(&line[from], lv_draw_buf_goto_xy(s.picture, x, y), (to - from) * sizeof(uint16_t));
}

static void fill_rows(uint8_t *dst, int stride, int row, int rows, void *arg)
{
    const lv_area_t *window = arg, *path = &s.path, *content = &s.content;
    int32_t end = path->x2 + 1;
    int32_t from = LV_CLAMP(path->x1, content->x1 + s.dx, end), to = LV_CLAMP(path->x1, content->x2 + s.dx + 1, end);
    for (int32_t y = window->y1 + row; rows > 0; rows--, y++, dst += stride) {
        uint16_t *line = (uint16_t *)dst - window->x1;
        if (!s.sent) {
            copy(line, window->x1, window->x2 + 1, window->x1, y);
        }
        if (y < path->y1 || y > path->y2) {
            continue;
        }
        if (from < to && y - s.dy >= content->y1 && y - s.dy <= content->y2) {
            fill(line, path->x1, from);
            copy(line, from, to, from - s.dx, y - s.dy);
            fill(line, to, end);
        } else {
            fill(line, path->x1, end);
        }
        for (int i = 0; i < s.still_count; i++) {
            const lv_area_t *still = &s.still[i];
            if (y >= still->y1 && y <= still->y2) {
                copy(line, still->x1, still->x2 + 1, still->x1, y);
            }
        }
    }
}

/* How many pixels it sent. */
static int32_t send(void)
{
    lv_area_t window = { 0, 0, muse_board->width - 1, muse_board->height - 1 };
    if (s.sent) {
        window = s.path;
    }
    muse_board->draw_frame(window.x1, window.y1, window.x2 + 1, window.y2 + 1, PIECE_ROWS, fill_rows, &window);
    s.sent = true;
    return lv_area_get_size(&window);
}

/* ---- What to slide ---- */

static bool any_shown(lv_obj_t *parent, uint32_t from)
{
    for (uint32_t i = from; i < lv_obj_get_child_count(parent); i++) {
        if (!lv_obj_has_flag(lv_obj_get_child(parent, i), LV_OBJ_FLAG_HIDDEN)) {
            return true;
        }
    }
    return false;
}

bool muse_charm_on_top(lv_obj_t *screen)
{
    lv_obj_t *parent;
    for (; (parent = lv_obj_get_parent(screen)); screen = parent) {
        if (lv_obj_has_flag(screen, LV_OBJ_FLAG_HIDDEN) || any_shown(parent, lv_obj_get_index(screen) + 1)) {
            return false;
        }
    }
    return screen == lv_screen_active() && !any_shown(lv_layer_top(), 0) && !any_shown(lv_layer_sys(), 0);
}

static void join(lv_area_t *area, const lv_area_t *more, bool first)
{
    if (first) {
        *area = *more;
    } else {
        lv_area_join(area, area, more);
    }
}

/* What moves, all but the top bar and the scroll indicator, and all it crosses. False if nothing does. */
static bool find_content(lv_obj_t *screen, int32_t offset, const lv_area_t *display)
{
    lv_area_t still[STILL_MAX];
    int stills = 0;
    bool found = false;
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
        lv_obj_t *child = lv_obj_get_child(screen, i);
        if (lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        lv_area_t area;
        lv_obj_get_coords(child, &area);
        int32_t more = lv_obj_get_ext_draw_size(child);
        lv_area_increase(&area, more, more);
        if (lv_obj_has_flag(child, LV_OBJ_FLAG_FLOATING)) {
            int at = LV_MIN(stills, STILL_MAX - 1);
            join(&still[at], &area, at == stills);
            stills = at + 1;
        } else {
            join(&s.content, &area, !found);
            found = true;
        }
    }
    if (!found || !lv_area_intersect(&s.content, &s.content, display)) {
        return false;
    }
    s.path = s.content;
    int32_t *start = s.upright ? &s.path.y1 : &s.path.x1, *end = s.upright ? &s.path.y2 : &s.path.x2;
    *start += LV_MIN(offset, 0);
    *end += LV_MAX(offset, 0);
    s.path.x1 &= ~1, s.path.y1 &= ~1;
    s.path.x2 |= 1, s.path.y2 |= 1;
    lv_area_intersect(&s.path, &s.path, display);
    for (int i = 0; i < stills; i++) {
        s.still_count += lv_area_intersect(&s.still[s.still_count], &still[i], &s.path);
    }
    return true;
}

static bool begin(lv_obj_t *screen, int32_t offset)
{
    lv_display_t *display = lv_obj_get_display(screen);
    lv_area_t all = { 0, 0, muse_board->width - 1, muse_board->height - 1 };
    lv_obj_update_layout(lv_screen_active());
    if (!muse_board->draw_frame || !find_content(screen, offset, &all)) {
        return false;
    }
    s.picture = lv_draw_buf_create(muse_board->width, muse_board->height, lv_display_get_color_format(display), LV_STRIDE_AUTO);
    if (!s.picture) {
        return false;
    }
    if (lv_obj_get_style_bg_opa(screen, 0) == LV_OPA_COVER) {
        uint16_t color = lv_color_to_u16(lv_obj_get_style_bg_color(screen, 0));
        s.background = lv_color_swap_16(color);
    } else {
        lv_draw_buf_clear(s.picture, NULL);
    }
    muse_charm_draw(&screen, 1, s.picture, &all);
    lv_inv_area(display, NULL);   /* the picture has it */
    return true;
}

/* ---- The slide ---- */

/* LVGL draws nothing meanwhile: what changes waits. */
static void hold_display(bool hold)
{
    lv_display_t *display = lv_display_get_default();
    if (display) {   /* not when it goes, and the screen with it */
        lv_timer_t *refresh = lv_display_get_refr_timer(display);
        lv_timer_set_period(refresh, hold ? HOLD_MS : LV_DEF_REFR_PERIOD);
        lv_timer_reset(refresh);
    }
}

static void step(void *screen, int32_t offset)
{
    muse_ui_fps_begin();
    if (!muse_charm_on_top(screen) || (!s.picture && !begin(screen, offset))) {
        lv_anim_delete(screen, step);   /* LVGL draws what shows */
        return;
    }
    bool first = !s.sent;
    *(s.upright ? &s.dy : &s.dx) = offset;
    int32_t pixels = send();
    if (first) {
        lv_anim_get(screen, step)->last_timer_run = lv_tick_get();   /* the drawing took none of the slide's time */
    }
    muse_ui_fps_end(pixels);
}

static void on_end(lv_anim_t *a)
{
    (void)a;
    if (s.picture) {
        lv_draw_buf_destroy(s.picture);
        if (s.dx || s.dy) {
            lv_obj_invalidate(lv_screen_active());   /* cut short */
        }
    }
    s = (slide_t){ 0 };
    s_screen = NULL;
    hold_display(false);
}

bool muse_charm_sliding(void)
{
    return s_screen;
}

void muse_charm_slide_in(lv_obj_t *screen, muse_charm_move_t move)
{
    if (s_screen) {
        lv_anim_delete(s_screen, step);
    }
    if (move == MUSE_CHARM_STAY || muse_settings_reduce_motion()) {
        return;
    }
    s_screen = screen;
    s.upright = move == MUSE_CHARM_UP || move == MUSE_CHARM_DOWN;
    hold_display(true);
    int offset = muse_charm_px(DISTANCE);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, screen);
    lv_anim_set_exec_cb(&a, step);
    lv_anim_set_deleted_cb(&a, on_end);
    lv_anim_set_early_apply(&a, false);   /* first when LVGL would draw: another change may still come */
    lv_anim_set_values(&a, move == MUSE_CHARM_BACK || move == MUSE_CHARM_DOWN ? -offset : offset, 0);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
