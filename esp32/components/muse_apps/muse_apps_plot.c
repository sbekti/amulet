/*
 * The API's W_PLOT: bars or a grid of levels, over all of the object, or a flat picture in runs of a color. It keeps the app's numbers and no pixels: they are
 * worked out as LVGL draws, straight into its buffer in the panel's byte order. A canvas would take each pixel through
 * PSRAM twice, which is most of a frame's time. Under LVGL's lock, as the object table is.
 */

#include <math.h>
#include <string.h>

#include "lvgl.h"
#include "src/misc/lv_area_private.h"   /* lv_area_intersect, lv_area_is_in */
#include "muse_apps_priv.h"
#include "muse_apps_ui_priv.h"

enum { LAYERS = 7, COLORS = 256, RUNS = -1, RIDGES = -2, LIGHT = 8, MAX_COLUMNS = 4095 };   /* RUNS and RIDGES: in place of layers. LIGHT: the first lit color */
enum { MAX_LINES = 64, MAX_POINTS = 256, MAX_WIDTH = 512, SHADES = 32 };                    /* of ridges */

typedef struct {
    int32_t columns, rows, layers;   /* bars have layers, levels and runs have rows */
    size_t room, runs;               /* bytes at data; how many runs */
    int32_t light_x, lines;          /* where the runs' light is centered; lines down the picture */
    bool lit;
    uint16_t edge;                   /* RGB565, of the light */
    uint16_t colors[COLORS];         /* RGB565: each level's, or the background's and then each layer's */
    uint16_t data[];                 /* the bars' heights, the lowest layer first; a byte for each level; or the runs, and what comes after them (row_starts) */
} plot_t;

/* What LVGL asks for: the plot's pixels from x0 to x1 and y0 to y1, which start at `out`. */
typedef struct {
    uint16_t *out;
    int32_t stride, x0, y0, x1, y1, w, h;   /* w and h: all of the plot */
    uint16_t line_color;
    uint8_t line_opa;
    bool swapped;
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

static void span(uint16_t *out, int32_t width, uint16_t color)
{
    if (width > 0 && ((uintptr_t)out & 2)) {
        *out++ = color;
        width--;
    }
    const uint32_t both = color | (uint32_t)color << 16;
    for (; width > 1; width -= 2, out += 2) *(pair_t *)out = both;
    if (width > 0) *out = color;
}

/* After the runs: where each row's start. */
static uint32_t *row_starts(const plot_t *p)
{
    return (uint32_t *)(p->data + ((p->runs + 1) & ~(size_t)1));
}

/* After those: half of the width of each row's light, in sixteenths of a pixel. */
static uint16_t *row_lights(const plot_t *p)
{
    return (uint16_t *)(row_starts(p) + p->rows);
}

/* A row's pixels from x to before `to`, in the colors from `colors` on. */
static void draw_row(const uint16_t *run, const uint16_t *colors, uint16_t *out, int32_t x, int32_t to)
{
    for (int32_t end = 0; x < to; run++) {
        end += *run & 0xfff;
        const int32_t stop = LV_MIN(end, to);
        if (stop > x) {
            span(out, stop - x, colors[*run >> 12]);
            out += stop - x;
            x = stop;
        }
    }
}

static void mix(uint16_t *pixel, uint16_t color, int32_t much, bool swapped)
{
    const uint16_t under = swapped ? lv_color_swap_16(*pixel) : *pixel, mixed = lv_color_16_16_mix(color, under, (uint8_t)much);
    *pixel = swapped ? lv_color_swap_16(mixed) : mixed;
}

/* A smooth line, 2 px thick, where a row's light ends: around x, from the view's left, which moves by `slope` px from a
 * row to the next. */
static void draw_edge(const plot_t *p, uint16_t *line, const view_t *v, float x, float slope)
{
    const float across = sqrtf(1 + slope * slope), reach = 1.5f * across;
    const int32_t from = LV_MAX(0, (int32_t)floorf(x - reach)), to = LV_MIN(v->x1 - v->x0, (int32_t)(x + reach));
    for (int32_t i = from; i <= to; i++) {
        const float cover = 1.5f - fabsf((float)i + 0.5f - x) / across;
        if (cover > 0) mix(line + i, p->edge, cover >= 1 ? 255 : (int32_t)(cover * 255), v->swapped);
    }
}

/* The picture goes on sideways: past its last column comes its first again. */
static void draw_runs(const plot_t *p, const uint16_t *colors, const view_t *v)
{
    const uint32_t *starts = row_starts(p);
    const uint16_t *lights = row_lights(p);
    const int32_t whole = p->columns * 8, end = v->x1 + 1;   /* whole: a light as wide as the row */
    uint16_t *line = v->out;
    for (int32_t j = v->y0; j <= v->y1; j++, line += v->stride) {
        if (j >= p->rows) {
            span(line, end - v->x0, colors[0]);
            continue;
        }
        const int32_t light = p->lit ? LV_MIN(lights[j], whole) : 0, width = light >= whole ? p->columns : light / 8;
        const int32_t left = p->light_x - light / 16;
        for (int32_t x = v->x0, to; x < end; x = to) {   /* to where the picture or its light begins or ends */
            const int32_t column = x % p->columns, in = ((x - left) % p->columns + p->columns) % p->columns;
            const bool lit = in < width;
            to = LV_MIN(LV_MIN(x + (lit ? width : p->columns) - in, x + p->columns - column), end);
            draw_row(p->data + starts[j], colors + (lit ? LIGHT : 0), line + (x - v->x0), column, column + to - x);
        }
        const int32_t parts = LV_MIN(p->lines + 1, p->columns);
        for (int32_t turn = v->x0 - v->x0 % p->columns; p->lines && turn < end; turn += p->columns) {
            for (int32_t k = 0; k < parts; k++) {
                const int32_t at = turn + k * p->columns / parts;
                if (at >= v->x0 && at < end) mix(line + (at - v->x0), v->line_color, v->line_opa, v->swapped);
            }
        }
        if (light && light < whole) {
            const int32_t above = j ? LV_MIN(lights[j - 1], whole) : light, below = j + 1 < p->rows ? LV_MIN(lights[j + 1], whole) : light;
            const float slope = (float)LV_MAX(LV_ABS(above - light), LV_ABS(below - light)) / 16;
            for (int32_t turn = v->x0 / p->columns - 1; turn <= v->x1 / p->columns + 1; turn++) {
                const float middle = (float)(p->light_x + turn * p->columns - v->x0);
                draw_edge(p, line, v, middle - (float)light / 16, slope);
                draw_edge(p, line, v, middle + (float)light / 16, slope);
            }
        }
    }
}

/* A line of ridges, as the app gives it. */
typedef struct {
    int16_t x, y, width, height, thick;   /* sixteenths of a pixel */
    uint16_t color;
} ridge_t;

/* From the front to the back. A pixel is a line's, or hidden by one, or still black, so none is written twice and none is read.
 * Places are in 256ths of a pixel, counted from the plot's corner, not the view's, so that its pieces fit together. */
static void draw_ridges(const plot_t *p, const uint16_t *colors, const view_t *v)
{
    enum { ONE = 256 };
    const ridge_t *ridge = (const ridge_t *)p->data;
    const uint8_t *height = (const uint8_t *)(ridge + p->rows);
    const int32_t width = LV_MIN(v->x1 - v->x0 + 1, MAX_WIDTH), rows = v->y1 - v->y0 + 1;   /* no screen here is wider */
    int16_t top[MAX_WIDTH];   /* of what each column shows so far */
    for (int32_t j = 0; j < rows; j++) span(v->out + j * v->stride, v->x1 - v->x0 + 1, colors[0]);
    for (int32_t i = 0; i < width; i++) top[i] = (int16_t)rows;
    for (int32_t n = 0; n < p->rows; n++, ridge++, height += p->columns) {
        const int32_t foot = ridge->y * (ONE / 16), half = ridge->thick * (ONE / 32) + ONE / 2;
        const int32_t first = v->y0 * ONE - half, last = (v->y1 + 1) * ONE + half;   /* what a line outside of these leaves alone */
        if (foot < first || foot - ridge->height * (ONE / 16) > last) continue;
        uint16_t shades[SHADES + 1];
        for (int32_t i = 0; i <= SHADES; i++) {
            const uint16_t shade = lv_color_16_16_mix(ridge->color, 0, (uint8_t)(i * 255 / SHADES));
            shades[i] = v->swapped ? lv_color_swap_16(shade) : shade;
        }
        const float step = ridge->width / 16.0f / (float)(p->columns - 1), start = ridge->x / 16.0f - 0.5f;
        int32_t next = foot - height[0] * ridge->height / 255 * (ONE / 16), to = (int32_t)ceilf(start);
        for (int32_t k = 1; k < p->columns; k++) {
            const int32_t y = next, begin = to;
            next = foot - height[k] * ridge->height / 255 * (ONE / 16);
            to = (int32_t)ceilf(start + step * (float)k);
            const int32_t from = LV_MAX(v->x0, begin), end = LV_MIN(v->x0 + width, to);
            const int32_t highest = LV_MIN(y, next), lowest = LV_MAX(y, next);
            if (from >= end || highest > last) continue;
            if (lowest < first) {   /* over the view: all of it is behind the line */
                memset(&top[from - v->x0], 0, (size_t)(end - from) * sizeof(top[0]));
                continue;
            }
            const float slope = (float)(next - y) / (step * ONE), across = sqrtf(1 + slope * slope);
            const int32_t reach = (int32_t)((float)half * across), dark = (int32_t)(SHADES * ONE / across), rise = (int32_t)(slope * ONE * 16);
            /* From the first pixel's middle to the next one's, in finer steps still. */
            int32_t at = (y - v->y0 * ONE - ONE / 2) * 16 + (int32_t)(((float)begin - start - step * (float)(k - 1)) * slope * ONE * 16) + (from - begin) * rise;
            const int32_t above = highest - v->y0 * ONE - half - ONE / 2, below = lowest - v->y0 * ONE + half - ONE / 2;   /* a steep line ends where it turns */
            int16_t *hidden = &top[from - v->x0];
            for (int32_t i = from; i < end; i++, at += rise, hidden++) {
                if (!*hidden) continue;
                const int32_t middle = at >> 4;
                const int32_t low = LV_MAX((LV_MAX(middle - reach, above) >> 8) + 1, 0);
                if (low >= *hidden) continue;
                const int32_t high = LV_MIN(LV_MIN(middle + reach, below) >> 8, *hidden - 1);
                uint16_t *pixel = v->out + low * v->stride + (i - v->x0);
                for (int32_t j = low; j <= high; j++, pixel += v->stride) {
                    const int32_t shade = (reach - LV_ABS(j * ONE - middle)) * dark >> 16;
                    *pixel = shades[LV_CLAMP(0, shade, SHADES)];
                }
                *hidden = (int16_t)low;
            }
        }
    }
}

static void paint(const plot_t *p, bool swapped, view_t *view)
{
    view->swapped = swapped;
    uint16_t colors[COLORS];
    for (int i = 0; i < COLORS; i++) colors[i] = swapped ? lv_color_swap_16(p->colors[i]) : p->colors[i];
    (p->layers == RUNS ? draw_runs : p->layers == RIDGES ? draw_ridges : p->layers ? draw_bars : draw_levels)(p, colors, view);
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
        .line_color = lv_color_to_u16(lv_obj_get_style_line_color(obj, 0)), .line_opa = lv_obj_get_style_line_opa(obj, 0),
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
static plot_t *hold(void **ext, const void *data, size_t len, size_t room)
{
    plot_t *p = *ext;
    if (!p || p->room < room) {
        plot_t *more = muse_apps_alloc(sizeof(*p) + room);
        if (!more) return NULL;
        memset(more, 0, sizeof(*more));
        more->room = room;
        muse_apps_free(p);
        *ext = p = more;
    }
    memcpy(p->data, data, len);
    return p;
}

static void set_colors(plot_t *p, const void *colors, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        uint32_t color;
        memcpy(&color, (const uint8_t *)colors + i * 4, 4);
        p->colors[i] = lv_color_to_u16(lv_color_hex(color & 0xffffff));
    }
}

/* One layer in the colors it had: only what lies between its old and its new top changes. In parts, as a slope's whole box would be
 * most of the plot. */
static bool invalidate_tops(const plot_t *p, lv_obj_t *obj, int32_t columns, const uint16_t *heights, uint32_t layers, const uint8_t *colors)
{
    enum { PARTS = 16 };
    if (!p || p->layers != 1 || layers != 1 || p->columns != columns) return false;
    for (int i = 0; i < 2; i++) {
        uint32_t color;
        memcpy(&color, colors + i * 4, 4);
        if (p->colors[i] != lv_color_to_u16(lv_color_hex(color & 0xffffff))) return false;
    }
    lv_area_t all;
    lv_obj_get_coords(obj, &all);
    const int32_t width = lv_area_get_width(&all);
    for (int32_t n = 0; n < PARTS; n++) {
        const int32_t from = n * columns / PARTS, to = (n + 1) * columns / PARTS;
        int32_t low = INT32_MAX, high = 0;
        for (int32_t i = from; i < to; i++) {
            if (heights[i] == p->data[i]) continue;
            low = LV_MIN(low, LV_MIN(heights[i], p->data[i]));
            high = LV_MAX(high, LV_MAX(heights[i], p->data[i]));
        }
        if (low >= high) continue;
        const lv_area_t part = { all.x1 + from * width / columns, all.y2 + 1 - high, all.x1 + (to * width + columns - 1) / columns - 1, all.y2 - low };
        lv_obj_invalidate_area(obj, &part);
    }
    return true;
}

int32_t muse_apps_plot_bars(lv_obj_t *obj, void **ext, int32_t columns, const void *heights, uint32_t len, const void *colors, uint32_t colors_len)
{
    const uint32_t layers = colors_len / 4 - 1;
    if (columns < 1 || colors_len < 8 || layers > LAYERS || colors_len % 4 || len != (uint64_t)layers * (uint32_t)columns * 2) {
        return GADGET_ERR_ARG;
    }
    const bool part = invalidate_tops(*ext, obj, columns, heights, layers, colors);
    plot_t *p = hold(ext, heights, len, len);
    if (!p) return GADGET_ERR_NO_MEMORY;
    p->columns = columns;
    p->layers = (int32_t)layers;
    set_colors(p, colors, layers + 1);
    if (!part) lv_obj_invalidate(obj);
    return 0;
}

int32_t muse_apps_plot_levels(lv_obj_t *obj, void **ext, int32_t columns, const void *levels, uint32_t len, const void *colors, uint32_t colors_len)
{
    if (columns < 1 || !len || len % (uint32_t)columns || colors_len != COLORS * 2) {
        return GADGET_ERR_ARG;
    }
    plot_t *p = hold(ext, levels, len, len);
    if (!p) return GADGET_ERR_NO_MEMORY;
    p->columns = columns;
    p->rows = (int32_t)(len / (uint32_t)columns);
    p->layers = 0;
    memcpy(p->colors, colors, colors_len);
    lv_obj_invalidate(obj);
    return 0;
}

int32_t muse_apps_plot_runs(lv_obj_t *obj, void **ext, int32_t columns, const void *runs, uint32_t len, const void *colors, uint32_t colors_len)
{
    const uint32_t count = len / 2;
    if (columns < 1 || columns > MAX_COLUMNS || !count || len % 2 || !colors_len || colors_len % 4 || colors_len > 16 * 4) {
        return GADGET_ERR_ARG;
    }
    int32_t x = 0, rows = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint16_t run;
        memcpy(&run, (const uint8_t *)runs + i * 2, 2);
        x += run & 0xfff;
        if (!(run & 0xfff) || x > columns || run >> 12 >= colors_len / 4) return GADGET_ERR_ARG;
        if (x == columns) {
            rows++;
            x = 0;
        }
    }
    if (x) return GADGET_ERR_ARG;
    plot_t *p = hold(ext, runs, len, ((size_t)count + 1) / 2 * 4 + (size_t)rows * 6);
    if (!p) return GADGET_ERR_NO_MEMORY;
    p->columns = columns;
    p->rows = rows;
    p->layers = RUNS;
    p->runs = count;
    p->lit = false;
    p->lines = 0;
    uint32_t *starts = row_starts(p);
    for (uint32_t i = 0; i < count; i++) {
        if (!x) *starts++ = i;
        x += p->data[i] & 0xfff;
        if (x == columns) x = 0;
    }
    set_colors(p, colors, colors_len / 4);
    lv_obj_invalidate(obj);
    return 0;
}

int32_t muse_apps_plot_ridges(lv_obj_t *obj, void **ext, int32_t points, const void *heights, uint32_t len, const void *lines, uint32_t lines_len)
{
    const uint32_t count = lines_len / sizeof(ridge_t);
    if (points < 2 || points > MAX_POINTS || !count || count > MAX_LINES || lines_len % sizeof(ridge_t) || len != count * (uint32_t)points) {
        return GADGET_ERR_ARG;
    }
    for (uint32_t i = 0; i < count; i++) {
        ridge_t line;
        memcpy(&line, (const ridge_t *)lines + i, sizeof(line));
        if (line.width <= 0 || line.height < 0 || line.thick < 0) return GADGET_ERR_ARG;
    }
    plot_t *p = hold(ext, lines, lines_len, lines_len + len);
    if (!p) return GADGET_ERR_NO_MEMORY;
    memcpy((uint8_t *)p->data + lines_len, heights, len);
    p->columns = points;
    p->rows = (int32_t)count;
    p->layers = RIDGES;
    p->colors[0] = 0;
    lv_obj_invalidate(obj);
    return 0;
}

int32_t muse_apps_plot_light(lv_obj_t *obj, void **ext, int32_t x, const void *halves, uint32_t len, int32_t color)
{
    plot_t *p = *ext;
    if (!p || p->layers != RUNS || len != (uint32_t)p->rows * 2) {
        return GADGET_ERR_ARG;
    }
    memcpy(row_lights(p), halves, len);
    p->light_x = (x % p->columns + p->columns) % p->columns;
    p->edge = lv_color_to_u16(lv_color_hex((uint32_t)color & 0xffffff));
    p->lit = true;
    lv_obj_invalidate(obj);
    return 0;
}

int32_t *muse_apps_plot_lines(void *ext)
{
    plot_t *p = ext;
    return p ? &p->lines : NULL;
}
