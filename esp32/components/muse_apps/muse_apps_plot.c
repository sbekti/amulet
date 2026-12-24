/*
 * The API's W_PLOT: bars or a grid of levels, over all of the object. It keeps the app's numbers and no pixels: they are
 * worked out as LVGL draws, straight into its buffer in the panel's byte order. A canvas would take each pixel through
 * PSRAM twice, which is most of a frame's time. Under LVGL's lock, as the object table is.
 */

#include <string.h>

#include "lvgl.h"
#include "src/misc/lv_area_private.h"   /* lv_area_intersect, lv_area_is_in */
#include "muse_apps_priv.h"
#include "muse_apps_ui_priv.h"

enum { LAYERS = 7, COLORS = 256 };

typedef struct {
    int32_t columns, rows, layers;   /* bars have layers, levels have rows */
    size_t room;                     /* bytes at data */
    uint16_t colors[COLORS];         /* RGB565: each level's, or the background's and then each layer's */
    uint16_t data[];                 /* the bars' heights, the lowest layer first, or a byte for each level */
} plot_t;

/* What LVGL asks for: the plot's pixels from x0 to x1 and y0 to y1, which start at `out`. */
typedef struct {
    uint16_t *out;
    int32_t stride, x0, y0, x1, y1, w, h;   /* w and h: all of the plot */
} view_t;

typedef uint32_t __attribute__((may_alias)) pair_t;   /* two pixels: a column of a plot is often that wide */

static void fill(uint16_t *out, int32_t stride, int32_t width, int32_t rows, uint16_t color)
{
    if (width == 2 && !((uintptr_t)out & 2) && !(stride & 1)) {
        const uint32_t both = color | (uint32_t)color << 16;
        for (; rows > 0; rows--, out += stride) *(pair_t *)out = both;
        return;
    }
    for (; rows > 0; rows--, out += stride) {
        for (int32_t i = 0; i < width; i++) out[i] = color;
    }
}

/* Column by column, from its bottom: what a layer covers is done with. */
static void draw_bars(const plot_t *p, const uint16_t *colors, const view_t *v)
{
    for (int32_t i = v->x0, k = i * p->columns / v->w, end; i <= v->x1; i = end, k++) {
        end = ((k + 1) * v->w + p->columns - 1) / p->columns;
        if (end > v->x1 + 1) end = v->x1 + 1;
        uint16_t *top = v->out + (i - v->x0);
        int32_t left = v->y1 + 1;   /* rows above this one are still to fill */
        for (int32_t n = p->layers; n > 0; n--) {
            int32_t from = v->h - p->data[(n - 1) * p->columns + k];
            if (from < v->y0) from = v->y0;
            if (from >= left) continue;
            fill(top + (from - v->y0) * v->stride, v->stride, end - i, left - from, colors[n]);
            left = from;
        }
        fill(top, v->stride, end - i, left - v->y0, colors[0]);
    }
}

static void draw_levels(const plot_t *p, const uint16_t *colors, const view_t *v)
{
    uint16_t *line = v->out;
    for (int32_t j = v->y0; j <= v->y1; j++, line += v->stride) {
        const uint8_t *row = (const uint8_t *)p->data + j * p->rows / v->h * p->columns;
        if (v->w == 2 * p->columns && !(v->x0 & 1) && (v->x1 & 1) && !((uintptr_t)line & 2)) {
            pair_t *out = (pair_t *)line;
            for (const uint8_t *cell = row + v->x0 / 2, *end = row + v->x1 / 2; cell <= end; cell++) {
                const uint32_t color = colors[*cell];
                *out++ = color | color << 16;
            }
            continue;
        }
        for (int32_t i = v->x0; i <= v->x1; i++) line[i - v->x0] = colors[row[i * p->columns / v->w]];
    }
}

static void paint(const plot_t *p, bool swapped, const view_t *view)
{
    uint16_t colors[COLORS];
    for (int i = 0; i < COLORS; i++) colors[i] = swapped ? lv_color_swap_16(p->colors[i]) : p->colors[i];
    (p->layers ? draw_bars : draw_levels)(p, colors, view);
}

/* Until all that was asked for so far is on the layer. Another layer may have to be done first, so every one is looked at. */
static void finish(const lv_layer_t *layer)
{
    while (layer->draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
}

/* Faded, or on a layer with transparency: LVGL blends a picture of it. */
static void blend(const plot_t *p, lv_obj_t *obj, lv_layer_t *layer, const lv_area_t *area, view_t *view)
{
    lv_draw_buf_t *picture = lv_draw_buf_create(lv_area_get_width(area), lv_area_get_height(area), LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!picture) return;
    view->out = (uint16_t *)picture->data;
    view->stride = (int32_t)picture->header.stride / 2;
    paint(p, false, view);
    lv_draw_image_dsc_t image;
    lv_draw_image_dsc_init(&image);
    image.base.layer = layer;
    lv_obj_init_draw_image_dsc(obj, LV_PART_MAIN, &image);   /* the layer's opacity */
    image.src = picture;
    lv_draw_image(layer, &image, area);
    finish(layer);
    lv_draw_buf_destroy(picture);
}

static void draw(lv_event_t *e)
{
    const plot_t *p = *(plot_t **)lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const bool swapped = layer->color_format == LV_COLOR_FORMAT_RGB565_SWAPPED;
    lv_area_t all, area;
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_obj_get_coords(obj, &all);
    if (!p || !lv_area_intersect(&area, &all, &layer->_clip_area)) return;
    view_t view = {
        .x0 = area.x1 - all.x1, .y0 = area.y1 - all.y1, .x1 = area.x2 - all.x1, .y1 = area.y2 - all.y1,
        .w = lv_area_get_width(&all), .h = lv_area_get_height(&all),
    };
    if (layer->opa < LV_OPA_MAX || layer->recolor.alpha || (!swapped && layer->color_format != LV_COLOR_FORMAT_RGB565)) {
        blend(p, obj, layer, &area, &view);
        return;
    }
    if (!lv_draw_layer_alloc_buf(layer)) return;
    finish(layer);
    view.out = lv_draw_layer_go_to_xy(layer, area.x1 - layer->buf_area.x1, area.y1 - layer->buf_area.y1);
    view.stride = (int32_t)layer->draw_buf->header.stride / 2;
    paint(p, swapped, &view);
}

/* Nothing under it shows, so LVGL needn't draw that. */
static void cover(lv_event_t *e)
{
    lv_area_t all;
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_obj_get_coords(obj, &all);
    if (*(plot_t **)lv_event_get_user_data(e) && lv_area_is_in(lv_event_get_cover_area(e), &all, 0)) {
        lv_event_set_cover_res(e, LV_COVER_RES_COVER);
        lv_event_stop_processing(e);
    }
}

void muse_apps_plot_init(lv_obj_t *obj, void **ext)
{
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(obj, draw, LV_EVENT_DRAW_MAIN, ext);
    lv_obj_add_event_cb(obj, cover, LV_EVENT_COVER_CHECK | LV_EVENT_PREPROCESS, ext);
}

/* A plot with room for the data, kept from last time where it can be. */
static plot_t *hold(void **ext, const void *data, size_t len)
{
    plot_t *p = *ext;
    if (!p || p->room < len) {
        plot_t *more = muse_apps_alloc(sizeof(*p) + len);
        if (!more) return NULL;
        memset(more, 0, sizeof(*more));
        more->room = len;
        muse_apps_free(p);
        *ext = p = more;
    }
    memcpy(p->data, data, len);
    return p;
}

int32_t muse_apps_plot_bars(lv_obj_t *obj, void **ext, int32_t columns, const void *heights, uint32_t len, const void *colors, uint32_t colors_len)
{
    const uint32_t layers = colors_len / 4 - 1;
    if (columns < 1 || colors_len < 8 || layers > LAYERS || colors_len % 4 || len != (uint64_t)layers * (uint32_t)columns * 2) {
        return GADGET_ERR_ARG;
    }
    plot_t *p = hold(ext, heights, len);
    if (!p) return GADGET_ERR_NO_MEMORY;
    p->columns = columns;
    p->layers = (int32_t)layers;
    for (uint32_t i = 0; i <= layers; i++) {
        uint32_t color;
        memcpy(&color, (const uint8_t *)colors + i * 4, 4);
        p->colors[i] = lv_color_to_u16(lv_color_hex(color & 0xffffff));
    }
    lv_obj_invalidate(obj);
    return 0;
}

int32_t muse_apps_plot_levels(lv_obj_t *obj, void **ext, int32_t columns, const void *levels, uint32_t len, const void *colors, uint32_t colors_len)
{
    if (columns < 1 || !len || len % (uint32_t)columns || colors_len != COLORS * 2) {
        return GADGET_ERR_ARG;
    }
    plot_t *p = hold(ext, levels, len);
    if (!p) return GADGET_ERR_NO_MEMORY;
    p->columns = columns;
    p->rows = (int32_t)(len / (uint32_t)columns);
    p->layers = 0;
    memcpy(p->colors, colors, colors_len);
    lv_obj_invalidate(obj);
    return 0;
}
