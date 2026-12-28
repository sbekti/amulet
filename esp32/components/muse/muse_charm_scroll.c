/* How a list scrolls (muse_charm_scroll_picture). Most of it only moves, so its rows stay in a picture: a step draws the rows
 * that come into view, and sends the picture straight to the panel. LVGL would draw all of them again. A row of the list is always
 * in the same row of the picture, its place modulo the height, so nothing in there moves either. */
#include "muse_charm_ui.h"

#include <string.h>

#include "muse_board.h"
#include "muse_ui.h"

#include "src/misc/lv_area_private.h"

#define PIECE_ROWS 8

typedef struct {
    int32_t from, to;   /* rows of the list, wherever it is scrolled to. None: to < from */
} rows_t;

static struct {
    lv_obj_t *list;           /* scrolling */
    lv_draw_buf_t *picture;
    lv_area_t window;         /* its part of the display: the list, below the top bar */
    int32_t scroll;           /* where the list was when the display last got it */
    rows_t kept;              /* the picture has these */
    rows_t changed;           /* but not as they are now */
    bool moved;               /* LVGL is about to redraw the list because it scrolled */
} s;

static const rows_t NONE = { 0, -1 };

static bool none(rows_t rows)
{
    return rows.from > rows.to;
}

static rows_t both(rows_t a, rows_t b)
{
    return (rows_t){ LV_MAX(a.from, b.from), LV_MIN(a.to, b.to) };
}

/* The part of the display that only scrolls. False if there's more to it. */
static bool find_window(lv_obj_t *list, lv_area_t *window)
{
    lv_obj_t *screen = lv_obj_get_parent(list);
    lv_area_t display = { 0, 0, muse_board->width - 1, muse_board->height - 1 };
    lv_obj_get_coords(list, window);
    if (!muse_board->draw_frame || muse_charm_sliding() || !muse_charm_on_top(screen) ||
        lv_obj_get_scroll_dir(list) != LV_DIR_VER || lv_obj_get_scrollbar_mode(list) != LV_SCROLLBAR_MODE_OFF ||
        lv_obj_get_style_radius(list, 0) || lv_obj_get_style_border_width(list, 0) ||
        lv_obj_get_style_bg_grad_dir(list, 0) != LV_GRAD_DIR_NONE || !lv_area_intersect(window, window, &display)) {
        return false;
    }
    lv_area_t page;
    lv_obj_get_coords(screen, &page);
    if (!lv_area_is_in(&display, &page, 0)) {
        return false;
    }
    /* One color behind the list: the page's own, or the black behind it. */
    lv_obj_t *behind = screen;
    while (lv_obj_get_style_bg_opa(behind, 0) != LV_OPA_COVER && lv_obj_get_parent(behind)) {
        behind = lv_obj_get_parent(behind);
    }
    if (lv_obj_get_style_bg_grad_dir(behind, 0) != LV_GRAD_DIR_NONE ||
        (behind != screen && !lv_color_eq(lv_obj_get_style_bg_color(behind, 0), lv_color_black()))) {
        return false;
    }
    window->y1 += 2;   /* LVGL always has something to draw: these rows, or what the top bar covers */
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) {
        if (lv_obj_has_flag(lv_obj_get_child(list, i), LV_OBJ_FLAG_FLOATING)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
        lv_obj_t *other = lv_obj_get_child(screen, i);
        lv_area_t area, over;
        lv_obj_get_coords(other, &area);
        if (other != list && !lv_obj_has_flag(other, LV_OBJ_FLAG_HIDDEN) && lv_area_intersect(&over, &area, window)) {
            window->y1 = area.y2 + 1;
        }
    }
    window->y1 = (window->y1 + 1) & ~1;
    bool even = !(window->x1 & 1) && (window->x2 & 1) && (window->y2 & 1);   /* as the panel is written */
    return even && lv_area_get_height(window) > muse_board->height / 2;
}

/* The rows of the list in the window. */
static rows_t shown(void)
{
    int32_t scroll = lv_obj_get_scroll_y(s.list);
    return (rows_t){ s.window.y1 + scroll, s.window.y2 + scroll };
}

static int32_t picture_row(int32_t row)
{
    int32_t height = lv_area_get_height(&s.window);
    return (row % height + height) % height;
}

static void draw(rows_t rows)
{
    lv_obj_t *screen = lv_obj_get_parent(s.list);
    uint32_t stride = s.picture->header.stride;
    while (rows.from <= rows.to) {
        int32_t at = picture_row(rows.from), count = LV_MIN(rows.to - rows.from + 1, lv_area_get_height(&s.window) - at);
        lv_area_t area = { s.window.x1, rows.from - s.scroll, s.window.x2, rows.from - s.scroll + count - 1 };
        lv_draw_buf_t strip;
        lv_draw_buf_init(&strip, lv_area_get_width(&area), count, s.picture->header.cf, stride,
                         lv_draw_buf_goto_xy(s.picture, 0, at), count * stride);
        if (lv_obj_get_style_bg_opa(screen, 0) != LV_OPA_COVER) {
            lv_draw_buf_clear(&strip, NULL);
        }
        muse_charm_draw(&screen, 1, &strip, &area);
        rows.from += count;
    }
}

static void fill_rows(uint8_t *dst, int stride, int row, int rows, void *arg)
{
    (void)arg;
    for (row += s.window.y1 + s.scroll; rows > 0; rows--, row++, dst += stride) {
        memcpy(dst, lv_draw_buf_goto_xy(s.picture, 0, picture_row(row)), stride);
    }
}

static void on_display(lv_event_t *e);

static void stop(void)
{
    lv_display_remove_event_cb_with_user_data(lv_obj_get_display(s.list), on_display, NULL);
    lv_draw_buf_destroy(s.picture);
    memset(&s, 0, sizeof s);
}

static void leave_to_lvgl(void)
{
    lv_obj_t *list = s.list;
    stop();
    lv_obj_invalidate(list);
}

/* What changed since the last step goes to the panel. */
static void step(void)
{
    lv_obj_update_layout(lv_screen_active());
    lv_area_t window;
    if (!find_window(s.list, &window) || !lv_area_is_equal(&window, &s.window)) {
        leave_to_lvgl();
        return;
    }
    rows_t now = shown(), kept = both(s.kept, now), changed = both(s.changed, now);
    int32_t scroll = lv_obj_get_scroll_y(s.list);
    if (none(kept)) {
        kept = (rows_t){ now.to + 1, now.to };
    }
    rows_t above = { now.from, kept.from - 1 }, below = { kept.to + 1, now.to };
    if (scroll == s.scroll && none(above) && none(below) && none(changed)) {
        return;
    }
    s.scroll = scroll;
    draw(above);
    draw(below);
    draw(changed);
    s.kept = now;
    s.changed = NONE;
    muse_board->draw_frame(window.x1, window.y1, window.x2 + 1, window.y2 + 1, PIECE_ROWS, fill_rows, NULL);
    muse_ui_fps_add(lv_area_get_size(&window));
}

static void on_display(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) {
        step();
        if (s.list && !lv_obj_is_scrolling(s.list) && !lv_anim_get(s.list, NULL)) {
            stop();
        }
        return;
    }
    lv_area_t *area = lv_event_get_param(e), seen;   /* LVGL will redraw it */
    if (s.moved && lv_area_is_in(&s.window, area, 0)) {
        s.moved = false;
        area->y2 = s.window.y1 - 1;
    } else if (lv_area_intersect(&seen, area, &s.window)) {
        int32_t scroll = lv_obj_get_scroll_y(s.list);
        rows_t rows = { seen.y1 + scroll, seen.y2 + scroll };
        s.changed = none(s.changed) ? rows
                                    : (rows_t){ LV_MIN(s.changed.from, rows.from), LV_MAX(s.changed.to, rows.to) };
    }
}

bool muse_charm_scrolling(void)
{
    return s.list != NULL;
}

static void start(lv_obj_t *list)
{
    lv_area_t window;
    if (s.list == list) {
        return;
    }
    if (s.list) {
        leave_to_lvgl();
    }
    if (!find_window(list, &window)) {
        return;
    }
    lv_display_t *display = lv_obj_get_display(list);
    s.picture = lv_draw_buf_create(lv_area_get_width(&window), lv_area_get_height(&window), lv_display_get_color_format(display),
                                   LV_STRIDE_AUTO);
    if (!s.picture) {
        return;
    }
    s.list = list;
    s.window = window;
    s.scroll = lv_obj_get_scroll_y(list);
    s.kept = s.changed = NONE;
    lv_display_add_event_cb(display, on_display, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_add_event_cb(display, on_display, LV_EVENT_REFR_START, NULL);
}

static void on_list(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_current_target_obj(e);
    if (lv_event_get_target_obj(e) != list) {
        return;
    }
    switch (lv_event_get_code(e)) {
    case LV_EVENT_SCROLL_BEGIN:
        if (lv_event_get_param(e) || lv_obj_is_scrolling(list)) {   /* animated or a finger's: code can also set the place at once */
            start(list);
        }
        break;
    case LV_EVENT_SCROLL:
        if (list == s.list) {
            s.moved = true;
            s.kept = both(s.kept, shown());   /* a change to what leaves isn't told */
        }
        break;
    case LV_EVENT_SCROLL_END:
        if (list == s.list) {   /* a refresh, which stops if no other scroll goes on */
            lv_area_t above = { s.window.x1, s.window.y1 - 2, s.window.x2, s.window.y1 - 1 };
            lv_obj_invalidate_area(list, &above);
        }
        break;
    case LV_EVENT_DELETE:
        if (list == s.list) {
            stop();
        }
        break;
    default:
        break;
    }
}

void muse_charm_scroll_picture(lv_obj_t *list)
{
    lv_obj_add_event_cb(list, on_list, LV_EVENT_ALL, NULL);
}
