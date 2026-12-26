/*
 * The charm's launcher, in place of muse_apps_launcher.c: the installed apps as a grid of icons and names in the
 * owner's order, then the Activity Monitor, the App Store and Settings.
 *
 * Tap a cell to open it. Hold it for its options: whether a swipe left or right on Home opens it, and for an app Move,
 * by tapping the app whose place it takes, and Remove.
 * Back (the left button, a swipe right) goes one step back.
 *
 * Built to move fast on little memory. An app is one label that draws its icon over its name. All cells share their
 * styles, and their places are arithmetic. The cells are drawn once, into a picture behind them, and then hidden: a
 * scroll only copies the picture. It takes 115 KB of PSRAM a row, and goes before an app opens, which needs that memory.
 * Without it the cells draw themselves, with the same look. The grid is no larger than three draw bands (DRAW_BUF_LINES
 * of the board), one for each row in view.
 *
 * LVGL's callbacks only post to the app task (muse_apps_post); the rest runs there, under LVGL's lock.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "lvgl.h"
#include "muse_app_view.h"
#include "muse_apps_icons.h"
#include "muse_apps_priv.h"
#include "muse_charm_ui.h"
#include "muse_nav_core.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_settings_ui.h"
#include "muse_state.h"
#include "muse_text.h"
#include "muse_ui.h"
#include "src/misc/lv_area_private.h"   /* lv_area_is_in */

#define NOTE_MS 3500
#define REST_MS 300    /* the grid still this long: a drag down is no longer one of a row of flicks */
#define IDLE_CLOSE_S 30   /* as Settings' (MENU_IDLE_CLOSE_MS) */

/* dp */
#define COLUMNS 3
#define ROWS 3   /* in view */
#define CELL 69
#define ICON_TOP 4
#define ICON 42
#define NAME_TOP (ICON_TOP + ICON + 3)
#define RING_GAP 1
#define RING_W 2
#define PRESSED_RADIUS 16

#define DIM LV_OPA_40
#define MARGIN 1   /* px, left and right of the cells: the panel is written in even columns, and the picture fills them */

/* What LVGL's callbacks post, beside the view's own events (muse_app_view.h) and MUSE_APPS_EV_ANSWER. */
enum { EV_TAP = 100, EV_HOLD };   /* a: the cell, b: the layout it was in */
/* MUSE_APPS_EV_ANSWER's a; b: a swipe's switch is on */
enum { ANSWER_CANCEL, ANSWER_REMOVE, ANSWER_ASK, ANSWER_MOVE, ANSWER_LEFT, ANSWER_RIGHT };

/* After the apps. */
static const struct {
    const char *id, *name, *symbol;
} SYSTEM[] = {
    {MUSE_SCREEN_ACTIVITY, "Activity", MUSE_CHARM_ICON_SPEED},
#if CONFIG_MUSE_APPS_ONLINE
    {MUSE_SCREEN_STORE, "App Store", MUSE_CHARM_ICON_STOREFRONT},
#endif
    {MUSE_SCREEN_SETTINGS, "Settings", MUSE_CHARM_ICON_SETTINGS},
};
#define SYSTEM_CELLS (int)(sizeof(SYSTEM) / sizeof(SYSTEM[0]))
#define CELLS_MAX (MUSE_APPS_MAX + SYSTEM_CELLS)

typedef enum { VIEW_GRID, VIEW_OPTIONS, VIEW_ASK, VIEW_MOVE } view_t;

typedef struct {
    char text[7];   /* its Material icon, or its initial. As long as leaves no padding: looks are compared whole */
    bool icon;
    int down;
    uint32_t disc, ink;
} look_t;

/* Everything about an open grid, gone with its screen. Large enough for malloc to put it in PSRAM. */
typedef struct {
    lv_obj_t *screen, *grid, *note;
    lv_obj_t *picture;      /* the cells, drawn: an image behind them, on the plain grid if there's memory */
    lv_obj_t *page;         /* the options or the question, over the grid */
    lv_obj_t *move_title;
    lv_obj_t *cells[CELLS_MAX];
    look_t looks[CELLS_MAX];
    muse_apps_entry_t apps[MUSE_APPS_MAX];
    int count;
    int layout;             /* counts up when cells change apps: a tap that began on an older one is dropped */
    int pressed;            /* the layout under the finger as it went down */
    unsigned revision;      /* of the store's list, as shown */
    view_t view;
    char picked[MUSE_APPS_ID_MAX];   /* what was held; "" on the plain grid */
    uint32_t note_until;    /* ms; 0: no note */
    uint32_t scrolled;      /* the tick the grid last moved at */
} grid_t;

static const muse_apps_origin_t s_origin = {.from = MUSE_APPS_FROM_LAUNCHER};
static grid_t *s;
static int s_scroll;   /* the grid's, as it last opened something */
static lv_style_t s_cell_style, s_pressed_style, s_disabled_style;

/* ---- How an app looks ---- */

static void shown_name(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s", name);
    muse_text_to_ascii(out, cap);
}

static look_t look_of(const muse_apps_entry_t *app)
{
    int color = muse_apps_color_find(app->color), glyph = muse_apps_glyph_find(app->icon);
    if (color < 0) {
        color = muse_apps_color_for_id(app->id);
    }
    look_t look = {.icon = glyph >= 0, .disc = muse_apps_colors[color].disc, .ink = muse_apps_colors[color].ink};
    if (look.icon) {
        snprintf(look.text, sizeof(look.text), "%s", muse_apps_glyphs[glyph].symbol);
        look.down = muse_charm_px(muse_apps_glyphs[glyph].down);
    } else {
        char name[MUSE_APPS_NAME_MAX + 8];
        shown_name(app->name, name, sizeof(name));
        look.text[0] = name[0] >= 'a' && name[0] <= 'z' ? (char)(name[0] - 32) : name[0];
    }
    return look;
}

static void draw_look(lv_layer_t *layer, const look_t *look, const lv_area_t *disc, lv_opa_t opa)
{
    lv_draw_rect_dsc_t circle;
    lv_draw_rect_dsc_init(&circle);
    circle.radius = LV_RADIUS_CIRCLE;
    circle.bg_color = lv_color_hex(look->disc);
    circle.bg_opa = opa;
    lv_draw_rect(layer, &circle, disc);

    lv_draw_label_dsc_t icon;
    lv_draw_label_dsc_init(&icon);
    icon.font = look->icon ? muse_charm_icon_font() : muse_charm_font(MUSE_CHARM_TITLE);
    icon.text = look->text;
    icon.color = lv_color_hex(look->ink);
    icon.opa = opa;
    icon.align = LV_TEXT_ALIGN_CENTER;
    lv_area_t box = *disc;
    int height = lv_font_get_line_height(icon.font);
    box.y1 += (lv_area_get_height(disc) - height) / 2 + look->down;
    box.y2 = box.y1 + height - 1;
    lv_draw_label(layer, &icon, &box);
}

static void on_disc_draw(lv_event_t *e)
{
    lv_area_t disc;
    lv_obj_get_coords(lv_event_get_target_obj(e), &disc);
    draw_look(lv_event_get_layer(e), lv_event_get_user_data(e), &disc, LV_OPA_COVER);
}

static void on_disc_deleted(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

static void add_disc(lv_obj_t *parent, int size, look_t shown)
{
    look_t *look = lv_malloc(sizeof(*look));
    if (!look) {
        return;
    }
    *look = shown;
    lv_obj_t *disc = lv_obj_create(parent);
    lv_obj_remove_style_all(disc);
    lv_obj_set_size(disc, size, size);
    lv_obj_remove_flag(disc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(disc, on_disc_draw, LV_EVENT_DRAW_MAIN, look);
    lv_obj_add_event_cb(disc, on_disc_deleted, LV_EVENT_DELETE, look);
}

void muse_apps_disc(lv_obj_t *parent, int size, const muse_apps_entry_t *app)
{
    add_disc(parent, size, look_of(app));
}

/* ---- The cells ---- */

static const char *cell_id(int i) { return i < s->count ? s->apps[i].id : SYSTEM[i - s->count].id; }

static int find(const char *id)
{
    for (int i = 0; id[0] && i < s->count + SYSTEM_CELLS; i++) {
        if (!strcmp(cell_id(i), id)) {
            return i;
        }
    }
    return -1;
}

/* The icon over the name, which the label has drawn. */
static void on_cell_draw(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    lv_obj_t *cell = lv_event_get_target_obj(e);
    lv_area_t disc;
    lv_obj_get_coords(cell, &disc);
    int size = muse_charm_px(ICON);
    disc.x1 += (lv_area_get_width(&disc) - size) / 2;
    disc.x2 = disc.x1 + size - 1;
    disc.y1 += muse_charm_px(ICON_TOP);
    disc.y2 = disc.y1 + size - 1;
    lv_layer_t *layer = lv_event_get_layer(e);
    draw_look(layer, &s->looks[i], &disc, lv_obj_has_state(cell, LV_STATE_DISABLED) ? DIM : LV_OPA_COVER);
    if (lv_obj_has_state(cell, LV_STATE_CHECKED)) {
        lv_draw_border_dsc_t ring;
        lv_draw_border_dsc_init(&ring);
        ring.radius = LV_RADIUS_CIRCLE;
        ring.color = lv_color_hex(MUSE_CHARM_PRIMARY);
        ring.width = muse_charm_px(RING_W);
        lv_area_increase(&disc, muse_charm_px(RING_GAP + RING_W), muse_charm_px(RING_GAP + RING_W));
        lv_draw_border(layer, &ring, &disc);
    }
}

static void on_cell(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s->pressed = s->layout;
        return;
    }
    muse_apps_post(code == LV_EVENT_LONG_PRESSED ? EV_HOLD : EV_TAP, (int)(intptr_t)lv_event_get_user_data(e), s->pressed);
}

static void init_styles(void)
{
    static bool done;
    if (done) {
        return;
    }
    done = true;
    int line = lv_font_get_line_height(muse_charm_font(MUSE_CHARM_BODY));
    lv_style_init(&s_cell_style);
    lv_style_set_text_font(&s_cell_style, muse_charm_font(MUSE_CHARM_BODY));
    lv_style_set_text_color(&s_cell_style, lv_color_hex(MUSE_CHARM_ON_SURFACE));
    lv_style_set_text_align(&s_cell_style, LV_TEXT_ALIGN_CENTER);
    lv_style_set_pad_top(&s_cell_style, muse_charm_px(NAME_TOP));
    lv_style_set_pad_bottom(&s_cell_style, muse_charm_px(CELL - NAME_TOP) - line);   /* one line */
    lv_style_set_radius(&s_cell_style, muse_charm_px(PRESSED_RADIUS));
    lv_style_set_bg_color(&s_cell_style, lv_color_hex(MUSE_CHARM_SURFACE));
    lv_style_set_opa_layered(&s_cell_style, LV_OPA_COVER);
    lv_style_init(&s_pressed_style);
    lv_style_set_bg_opa(&s_pressed_style, LV_OPA_COVER);
    lv_style_set_opa_layered(&s_pressed_style, LV_OPA_COVER);   /* over the picture */
    lv_style_init(&s_disabled_style);
    lv_style_set_text_opa(&s_disabled_style, DIM);
}

static lv_obj_t *add_cell(int i)
{
    void *index = (void *)(intptr_t)i;
    int size = muse_charm_px(CELL);
    lv_obj_t *c = lv_label_create(s->grid);
    lv_obj_remove_style_all(c);
    lv_obj_add_style(c, &s_cell_style, 0);
    lv_obj_add_style(c, &s_pressed_style, LV_STATE_PRESSED);
    lv_obj_add_style(c, &s_disabled_style, LV_STATE_DISABLED);
    lv_label_set_long_mode(c, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(c, size, size);
    lv_obj_set_pos(c, MARGIN + i % COLUMNS * size, i / COLUMNS * size);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);   /* a cut name would take the grid's swipes */
    lv_obj_add_event_cb(c, on_cell_draw, LV_EVENT_DRAW_MAIN_END, index);
    lv_obj_add_event_cb(c, on_cell, LV_EVENT_PRESSED, index);
    lv_obj_add_event_cb(c, on_cell, LV_EVENT_SHORT_CLICKED, index);
    lv_obj_add_event_cb(c, on_cell, LV_EVENT_LONG_PRESSED, index);
    return c;
}

/* ---- The picture ---- */

/* Hidden cells keep their touch and their names, and LVGL skips drawing them. */
static void hide_cells(bool hide)
{
    lv_style_set_opa_layered(&s_cell_style, hide ? LV_OPA_TRANSP : LV_OPA_COVER);
    lv_obj_report_style_change(&s_cell_style);
}

/* LVGL takes an image without a background for see-through, and would fill the screen black behind it in every frame. */
static void on_picture_cover(lv_event_t *e)
{
    lv_area_t picture;
    lv_obj_get_coords(lv_event_get_target_obj(e), &picture);
    if (lv_area_is_in(lv_event_get_cover_area(e), &picture, 0)) {
        lv_event_stop_processing(e);   /* the answer stays "covered" */
    }
}

static void on_picture_deleted(lv_event_t *e)
{
    lv_draw_buf_destroy(lv_event_get_user_data(e));
}

/* What shows stays the same, so nothing is drawn again. */
static void drop_picture(void)
{
    if (!s->picture) {
        return;
    }
    lv_display_t *display = lv_obj_get_display(s->grid);
    lv_display_enable_invalidation(display, false);
    lv_obj_delete(s->picture);
    s->picture = NULL;
    hide_cells(false);
    lv_display_enable_invalidation(display, true);
}

static void take_picture(void)
{
    int rows = (s->count + SYSTEM_CELLS + COLUMNS - 1) / COLUMNS;
    lv_display_t *display = lv_obj_get_display(s->grid);
    lv_draw_buf_t *pixels = lv_draw_buf_create(lv_obj_get_width(s->grid), rows * muse_charm_px(CELL),
                                               lv_display_get_color_format(display), LV_STRIDE_AUTO);
    if (!pixels) {
        hide_cells(false);   /* they draw themselves */
        return;
    }
    lv_draw_buf_clear(pixels, NULL);
    s->picture = lv_image_create(s->grid);
    lv_obj_add_event_cb(s->picture, on_picture_deleted, LV_EVENT_DELETE, pixels);
    lv_obj_add_event_cb(s->picture, on_picture_cover, LV_EVENT_COVER_CHECK | LV_EVENT_PREPROCESS, NULL);
    lv_obj_remove_flag(s->picture, LV_OBJ_FLAG_SNAPPABLE);
    lv_obj_move_to_index(s->picture, 0);
    lv_image_set_src(s->picture, pixels);
    lv_obj_update_layout(s->grid);
    lv_area_t area;
    lv_obj_get_coords(s->picture, &area);
    for (int i = 0; i < s->count + SYSTEM_CELLS; i++) {
        lv_obj_remove_state(s->cells[i], LV_STATE_PRESSED);   /* what a finger holds was another app's place */
    }
    muse_charm_draw(s->cells, s->count + SYSTEM_CELLS, pixels, &area);
    hide_cells(true);
}

/* These say whether it wasn't so already. */

static bool set_cell(int i, const char *name, look_t look)
{
    if (!s->cells[i]) {
        s->cells[i] = add_cell(i);
    } else if (!memcmp(&look, &s->looks[i], sizeof(look)) && !strcmp(lv_label_get_text(s->cells[i]), name)) {
        return false;
    }
    s->looks[i] = look;
    lv_label_set_text(s->cells[i], name);
    lv_obj_invalidate(s->cells[i]);
    return true;
}

/* While an app moves: a ring marks it (CHECKED), and the cells it can't take are dimmed (DISABLED). */
static bool mark(int i, lv_state_t state, bool on)
{
    if (lv_obj_has_state(s->cells[i], state) == on) {
        return false;
    }
    lv_obj_set_state(s->cells[i], state, on);
    lv_obj_invalidate(s->cells[i]);
    return true;
}

/* The cells as s->apps and the view have them. */
static void fill(void)
{
    int cells = s->count + SYSTEM_CELLS, rows = (cells + COLUMNS - 1) / COLUMNS;
    bool resized = !s->cells[cells - 1] || (cells < CELLS_MAX && s->cells[cells]), changed = resized;
    for (int i = 0; i < s->count; i++) {
        char name[MUSE_APPS_NAME_MAX + 8];
        shown_name(s->apps[i].name, name, sizeof(name));
        changed |= set_cell(i, name, look_of(&s->apps[i]));
    }
    for (int i = 0; i < SYSTEM_CELLS; i++) {
        look_t look = {.icon = true, .disc = MUSE_CHARM_SURFACE_HIGH, .ink = MUSE_CHARM_ON_SURFACE};
        snprintf(look.text, sizeof(look.text), "%s", SYSTEM[i].symbol);
        changed |= set_cell(s->count + i, SYSTEM[i].name, look);
    }
    for (int i = cells; i < CELLS_MAX && s->cells[i]; i++) {
        lv_obj_delete(s->cells[i]);
        s->cells[i] = NULL;
        s->looks[i] = (look_t){0};
    }
    int moving = s->view == VIEW_MOVE ? find(s->picked) : -1;
    for (int i = 0; i < cells; i++) {
        changed |= mark(i, LV_STATE_CHECKED, i == moving);
        changed |= mark(i, LV_STATE_DISABLED, moving >= 0 && i >= s->count);
        lv_obj_set_flag(s->cells[i], LV_OBJ_FLAG_SNAPPABLE, i / COLUMNS <= rows - ROWS);   /* the last rows can't be first */
    }
    if (changed) {
        drop_picture();
    }
    if (resized) {
        lv_obj_update_layout(s->grid);
        int above = lv_obj_get_scroll_top(s->grid), below = lv_obj_get_scroll_bottom(s->grid);
        if (above > 0 && below < 0) {   /* rows went; LVGL leaves this to us where scrolls snap */
            lv_obj_scroll_by(s->grid, 0, LV_MIN(above, -below), LV_ANIM_OFF);
        }
        lv_obj_send_event(s->grid, LV_EVENT_LAYOUT_CHANGED, NULL);   /* for the scroll indicator: its own size is the same */
    }
    if (!s->picture && s->view != VIEW_MOVE) {
        take_picture();
    }
}

/* ---- Notes ---- */

static void note(const char *format, const char *name)
{
    char text[MUSE_APPS_NAME_MAX + 32];
    snprintf(text, sizeof(text), format, name);
    muse_text_to_ascii(text, sizeof(text));
    if (!s->note) {
        s->note = muse_charm_label(s->screen, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE, "");
        lv_obj_set_style_bg_color(s->note, lv_color_hex(MUSE_CHARM_SURFACE_HIGH), 0);
        lv_obj_set_style_bg_opa(s->note, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s->note, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_hor(s->note, muse_charm_px(12), 0);
        lv_obj_set_style_pad_ver(s->note, muse_charm_px(3), 0);
        lv_obj_set_style_max_width(s->note, muse_charm_px(COLUMNS * CELL), 0);
        lv_label_set_long_mode(s->note, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(s->note, LV_ALIGN_BOTTOM_MID, 0, -muse_charm_px(6));
    }
    lv_label_set_text(s->note, text);
    s->note_until = (uint32_t)(esp_timer_get_time() / 1000) + NOTE_MS;
    if (!s->note_until) {
        s->note_until = 1;
    }
}

void muse_apps_launcher_note(const char *text)
{
    muse_app_view_lock();
    if (s) {
        note("%s", text);
#if CONFIG_MUSE_APPS_ONLINE
    } else if (muse_apps_online_ui_shown()) {
        muse_apps_online_ui_note(text);
#endif
    }
    muse_app_view_unlock();
}

void muse_apps_launcher_open_failed(const char *text)
{
    muse_app_view_lock();
#if CONFIG_MUSE_APPS_ONLINE
    if (muse_apps_online_ui_shown()) {
        muse_apps_online_ui_open_failed(text);
    } else
#endif
    muse_apps_launcher_note(text);
    muse_app_view_unlock();
}

/* ---- The options, the question and Move ---- */

static void on_answer(lv_event_t *e)
{
    if ((intptr_t)lv_event_get_user_data(e) != ANSWER_CANCEL && muse_passcode_guest_blocks()) return;
    muse_apps_post(MUSE_APPS_EV_ANSWER, (int)(intptr_t)lv_event_get_user_data(e), 0);
}

static lv_obj_t *answer_button(lv_obj_t *list, const char *icon, const char *text, uint32_t color, int answer)
{
    lv_obj_t *b = muse_charm_text_button(list, icon, text, color);
    lv_obj_add_event_cb(b, on_answer, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)answer);
    return b;
}

void muse_apps_ask_remove(lv_obj_t *parent, const char *app)
{
    char name[MUSE_APPS_NAME_MAX + 8], what[MUSE_APPS_NAME_MAX + 40];
    shown_name(app, name, sizeof(name));
    snprintf(what, sizeof(what), "%s and its data", name);
    lv_obj_t *list = muse_charm_dialog(parent, "Remove App?", what);
    answer_button(list, NULL, "Remove", MUSE_CHARM_ERROR, ANSWER_REMOVE);
    answer_button(list, NULL, "Cancel", MUSE_CHARM_ON_SURFACE, ANSWER_CANCEL);
}

static void on_swipe_switch(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (muse_passcode_guest_blocks()) {
        lv_obj_set_state(sw, LV_STATE_CHECKED, !on);
        return;
    }
    muse_apps_post(MUSE_APPS_EV_ANSWER, (int)(intptr_t)lv_event_get_user_data(e), on);
}

static lv_obj_t *swipe_switch(lv_obj_t *list, const char *id, const char *text, bool right)
{
    char opens[MUSE_HOME_SWIPE_CAP];
    muse_settings_home_swipe(right, opens);
    lv_obj_t *b = muse_charm_text_button(list, NULL, text, MUSE_CHARM_ON_SURFACE);
    lv_obj_set_style_text_align(lv_obj_get_child(b, 0), LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_t *sw = lv_switch_create(b);
    lv_obj_set_state(sw, LV_STATE_CHECKED, !strcmp(opens, id));
    muse_charm_switch(b, sw);
    lv_obj_add_event_cb(sw, on_swipe_switch, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)(right ? ANSWER_RIGHT : ANSWER_LEFT));
    return b;
}

static void build_options(lv_obj_t *parent, int cell)
{
    bool app = cell < s->count;
    lv_obj_t *list = muse_charm_list(parent);
    muse_charm_header(list, lv_label_get_text(s->cells[cell]));
    add_disc(list, muse_charm_px(ICON), s->looks[cell]);
    if (app && s->count > 1) {
        answer_button(list, MUSE_CHARM_ICON_OPEN_WITH, "Move", MUSE_CHARM_ON_SURFACE, ANSWER_MOVE);
    }
    muse_charm_group(swipe_switch(list, cell_id(cell), "Home Swipe Left", false));
    swipe_switch(list, cell_id(cell), "Home Swipe Right", true);
    if (app) {
        muse_charm_group(answer_button(list, MUSE_CHARM_ICON_DELETE, "Remove", MUSE_CHARM_ERROR, ANSWER_ASK));
    }
}

/* Over the top bar, which keeps its place under it. */
static lv_obj_t *build_move_title(const char *app)
{
    char text[MUSE_APPS_NAME_MAX + 16];
    snprintf(text, sizeof(text), "Move %s", app);
    muse_text_to_ascii(text, sizeof(text));
    lv_obj_t *band = lv_obj_create(s->screen);
    lv_obj_remove_style_all(band);
    lv_obj_set_size(band, lv_pct(100), 2 * muse_charm_top_bar_mid());
    lv_obj_set_style_bg_color(band, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
    lv_obj_add_flag(band, LV_OBJ_FLAG_FLOATING);
    lv_obj_remove_flag(band, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = muse_charm_label(band, MUSE_CHARM_TITLE, MUSE_CHARM_ON_BACKGROUND, text);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(l, muse_charm_px(COLUMNS * CELL), lv_font_get_line_height(muse_charm_font(MUSE_CHARM_TITLE)));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    return band;
}

/* Shows a view of what was picked, or the grid. */
static void go(view_t view, muse_charm_move_t move)
{
    int cell = find(s->picked);
    if (s->page) {
        lv_obj_delete(s->page);
        s->page = NULL;
    }
    if (s->move_title) {
        lv_obj_delete(s->move_title);
        s->move_title = NULL;
    }
    s->view = view;
    if (view == VIEW_OPTIONS || view == VIEW_ASK) {
        s->page = muse_apps_screen(lv_obj_get_parent(s->screen));
        if (view == VIEW_OPTIONS) {
            build_options(s->page, cell);
        } else {
            muse_apps_ask_remove(s->page, s->apps[cell].name);
        }
    } else if (view == VIEW_MOVE) {
        s->move_title = build_move_title(s->apps[cell].name);
    } else {
        s->picked[0] = '\0';
    }
    fill();
    muse_charm_slide_in(s->page ? s->page : s->screen, move);
}

/* ---- Acting on it ---- */

bool muse_apps_open_settings(const char *screen)
{
    bool activity = !strcmp(screen, MUSE_SCREEN_ACTIVITY);
    if (!activity && strcmp(screen, MUSE_SCREEN_SETTINGS)) {
        return false;
    }
    muse_ui_open_settings();   /* over what shows */
    if (activity) {
        muse_settings_ui_open("activity");
    }
    return true;
}

static void open_cell(int i)
{
    s_scroll = lv_obj_get_scroll_y(s->grid);
    if (i < s->count) {
        drop_picture();
        bool opening = muse_apps_store_open(&s_origin, s->apps[i].id);
        note(opening ? "Opening %s..." : "Busy. Try again.", s->apps[i].name);
    } else if (!muse_apps_open_settings(cell_id(i))) {
#if CONFIG_MUSE_APPS_ONLINE
        lv_obj_delete(s->screen);
        muse_apps_online_ui_show(muse_app_view_root());
#endif
    }
}

static void remove_picked(void)
{
    int i = find(s->picked);
    bool removing = muse_apps_store_remove(&s_origin, s->picked);
    note(removing ? "Removing %s..." : "Busy. Try again.", s->apps[i].name);
    go(VIEW_GRID, MUSE_CHARM_BACK);
}

/* The picked app to cell to: on the screen at once, then in the store. */
static void place(int to)
{
    int from = find(s->picked);
    if (to >= s->count || to == from || muse_passcode_guest_blocks()) {
        return;
    }
    if (!muse_apps_store_move(s->picked, to)) {
        note("Busy. Try again.", "");
        return;
    }
    muse_apps_entry_t app = s->apps[from];
    int step = to > from ? 1 : -1;
    for (int i = from; i != to; i += step) {
        s->apps[i] = s->apps[i + step];
    }
    s->apps[to] = app;
    s->layout++;
    go(VIEW_GRID, MUSE_CHARM_STAY);
}

static void back(void)
{
    switch (s->view) {
    case VIEW_GRID: muse_apps_launcher_close(); break;
    case VIEW_ASK: go(VIEW_OPTIONS, MUSE_CHARM_BACK); break;
    case VIEW_OPTIONS:
    case VIEW_MOVE: go(VIEW_GRID, MUSE_CHARM_BACK); break;
    }
}

static void answer(int a, bool on)
{
    if (s->view == VIEW_OPTIONS && a == ANSWER_MOVE) {
        go(VIEW_MOVE, MUSE_CHARM_BACK);
    } else if (s->view == VIEW_OPTIONS && a == ANSWER_ASK) {
        go(VIEW_ASK, MUSE_CHARM_OPEN);
    } else if (s->view == VIEW_OPTIONS && (a == ANSWER_LEFT || a == ANSWER_RIGHT)) {
        muse_settings_set_home_swipe(a == ANSWER_RIGHT, on ? s->picked : "");
    } else if (s->view == VIEW_ASK && a == ANSWER_REMOVE) {
        remove_picked();
    } else if (s->view == VIEW_ASK && a == ANSWER_CANCEL) {
        back();
    }
}

void muse_apps_launcher_event(int type, int a, int b)
{
    muse_app_view_lock();
#if CONFIG_MUSE_APPS_ONLINE
    if (muse_apps_online_ui_shown()) {
        muse_apps_online_ui_event(type, a, b);
        muse_app_view_unlock();
        return;
    }
#endif
    if (!s) {
        muse_app_view_unlock();
        return;
    }
    bool on_cell = b == s->layout && a >= 0 && a < s->count + SYSTEM_CELLS;
    switch (type) {
    case EV_TAP:
        if (on_cell && s->view == VIEW_GRID) {
            open_cell(a);
        } else if (on_cell && s->view == VIEW_MOVE) {
            place(a);
        }
        break;
    case EV_HOLD:
        if (on_cell && s->view == VIEW_GRID) {
            snprintf(s->picked, sizeof(s->picked), "%s", cell_id(a));
            go(VIEW_OPTIONS, MUSE_CHARM_OPEN);
        }
        break;
    case MUSE_APPS_EV_ANSWER:
        answer(a, b);
        break;
    case MUSE_APP_EV_BUTTON:   /* the others are the system's (muse_charm_buttons.h) */
        if (a == MUSE_APP_BUTTON_SECONDARY && b == MUSE_APP_BTN_DOWN) {
            back();
        }
        break;
    case MUSE_APP_EV_GESTURE:
        if (a == MUSE_APP_GESTURE_RIGHT) {
            back();
        }
        break;
    default:
        break;   /* touches on the background */
    }
    muse_app_view_unlock();
}

/* The store's list changed. */
static void refresh(unsigned revision)
{
    s->revision = revision;
    s->count = muse_apps_store_list(s->apps, MUSE_APPS_MAX);
    s->layout++;
    fill();
    const char *failure = muse_apps_store_failure();
    if (failure) {
        note("%s", failure);
    }
    if (s->view != VIEW_GRID && find(s->picked) < 0) {
        go(VIEW_GRID, MUSE_CHARM_BACK);   /* removed meanwhile */
    }
}

/* A few times a second: the apps as the store has them now, and the note's time. */
void muse_apps_launcher_frame(uint32_t now_ms)
{
    unsigned revision = muse_apps_store_revision();
    muse_app_view_lock();
#if CONFIG_MUSE_APPS_ONLINE
    if (muse_apps_online_ui_shown()) {
        muse_apps_online_ui_frame();
    }
#endif
    if (s && revision != s->revision && !muse_apps_store_moving()) {   /* else the old order would flash up */
        refresh(revision);
    }
    if (s && s->note_until && (int32_t)(s->note_until - now_ms) <= 0) {
        s->note_until = 0;
        lv_obj_delete(s->note);
        s->note = NULL;
    }
    if (muse_state_idle_secs() >= IDLE_CLOSE_S) {
        muse_apps_launcher_close();
    }
    muse_app_view_unlock();
}

/* ---- Opening it ---- */

lv_obj_t *muse_apps_screen(lv_obj_t *root)
{
    lv_obj_t *screen = lv_obj_create(root);
    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    return screen;
}

static void on_scroll(lv_event_t *e)
{
    (void)e;
    s->scrolled = lv_tick_get();
}

/* From its top, at rest: flicks to the top come in a row, and one too many must not close it. */
static bool can_pull(bool landing)
{
    return s && s->view == VIEW_GRID && lv_obj_get_scroll_y(s->grid) <= 0 &&
           (!landing || lv_tick_elaps(s->scrolled) > REST_MS);
}

static void on_deleted(lv_event_t *e)
{
    grid_t *gone = lv_event_get_user_data(e);   /* with the view's root: everything below it went too */
    if (s == gone) {
        s = NULL;
    }
    lv_free(gone);
}

bool muse_apps_launcher_show(bool back)
{
    muse_app_view_lock();
    lv_obj_t *root = muse_app_view_root();
#if CONFIG_MUSE_APPS_ONLINE
    if (root && muse_apps_online_ui_return(root, back)) {
        muse_app_view_unlock();
        return true;
    }
#endif
    s = root ? lv_malloc_zeroed(sizeof(*s)) : NULL;
    if (!s) {
        muse_app_view_unlock();
        return false;
    }
    init_styles();
    s->revision = muse_apps_store_revision();
    s->count = muse_apps_store_list(s->apps, MUSE_APPS_MAX);
    s->screen = muse_apps_screen(root);
    lv_obj_add_event_cb(s->screen, on_deleted, LV_EVENT_DELETE, s);

    int top = 2 * muse_charm_top_bar_mid(), side = muse_charm_px(COLUMNS * CELL);
    s->grid = lv_obj_create(s->screen);
    lv_obj_remove_style_all(s->grid);
    lv_obj_set_size(s->grid, side + 2 * MARGIN, side);
    lv_obj_align(s->grid, LV_ALIGN_TOP_MID, 0, top);
    lv_obj_set_ext_click_area(s->grid, top - MUSE_NAV_EDGE_PX);   /* drags can start beside it, but not the system's */
    lv_obj_set_scroll_dir(s->grid, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(s->grid, LV_SCROLL_SNAP_START);   /* whole rows */
    lv_obj_set_scrollbar_mode(s->grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s->grid, on_scroll, LV_EVENT_SCROLL, NULL);
    muse_app_view_set_pull(can_pull);
    muse_charm_top_bar(s->screen);
    muse_charm_scroll_indicator(s->grid, true);
    fill();
    lv_obj_scroll_to_y(s->grid, back ? s_scroll : 0, LV_ANIM_OFF);
    muse_charm_slide_in(s->screen, back ? MUSE_CHARM_BACK : MUSE_CHARM_UP);
    muse_app_view_unlock();
    return true;
}
