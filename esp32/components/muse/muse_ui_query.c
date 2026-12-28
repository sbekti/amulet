#include "muse_ui_query.h"
#include "sdkconfig.h"
#if CONFIG_MUSE_CHARM_TAILNET
#include "muse_settings_ui.h"
#endif

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "lvgl.h"
#include "muse_touch.h"
#include "src/core/lv_global.h"                     /* the running animations */
#include "src/core/lv_obj_class_private.h"           /* a widget's class name, as its role */
#include "src/misc/lv_anim_private.h"
#include "src/misc/lv_area_private.h"                /* lv_area_intersect */
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"   /* a key's area */

typedef struct {
    const char *text, *name;   /* what to match; NULL: anything */
    cJSON *items;              /* every match, or NULL to stop at the first */
    bool in_lists;             /* also what a list on the screen has out of view */
    lv_obj_t *found, *shown;   /* the widget a tap on the first match reaches, and the one that shows the text */
    lv_area_t first;
    lv_obj_t *last;            /* the last match: a named widget after its own label adds nothing */
} query_t;

static const char *name_of(lv_obj_t *obj)
{
#if LV_USE_OBJ_NAME
    return lv_obj_get_name(obj);
#else
    (void)obj;
    return NULL;
#endif
}

/* What a tap on a label reaches: its nearest clickable ancestor (a row, a button), or the label itself. */
static lv_obj_t *tappable(lv_obj_t *label)
{
    for (lv_obj_t *obj = label; obj; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_is_clickable(obj)) {
            return obj;
        }
    }
    return label;
}

static bool within(const lv_obj_t *obj, const lv_obj_t *parent)
{
    while (obj && obj != parent) obj = lv_obj_get_parent(obj);
    return obj;
}

/* A match: AREA, where it shows (cut to every ancestor's box, a scrolled list's), is where a finger taps; TARGET,
 * the widget that tap reaches, gives its name, role and state. True when it shows and stops a first-match query. */
static bool add(query_t *q, lv_obj_t *target, const char *text, lv_area_t area, lv_obj_t *shown)
{
    const char *name = name_of(target);
    if ((q->text && strcmp(text, q->text)) || (q->name && (!name || strcmp(name, q->name))) ||
        (!q->text && !q->name && !*text && !name) || (!*text && target == q->last)) {
        return false;
    }
    for (lv_obj_t *p = lv_obj_get_parent(shown); p; p = lv_obj_get_parent(p)) {
        lv_area_t box;
        lv_obj_get_coords(p, &box);
        if (!lv_area_intersect(&area, &area, &box)) {
            if (!q->in_lists || !(lv_obj_get_scroll_dir(p) & LV_DIR_VER) || lv_obj_get_scroll_top(p) + lv_obj_get_scroll_bottom(p) <= 0) {
                return false;
            }
            area = box;   /* where the list can bring it */
        }
    }
    q->last = target;
    if (!q->items) {
        q->found = target;
        q->shown = shown;
        q->first = area;
        return true;
    }
    cJSON *item = cJSON_CreateObject();
    const char *role = lv_obj_get_class(target)->name;
    cJSON_AddStringToObject(item, "text", text);
    cJSON_AddStringToObject(item, "name", name ? name : "");
    cJSON_AddStringToObject(item, "role", role && !strncmp(role, "lv_", 3) ? role + 3 : role ? role : "obj");
    cJSON_AddNumberToObject(item, "x", area.x1);
    cJSON_AddNumberToObject(item, "y", area.y1);
    cJSON_AddNumberToObject(item, "w", lv_area_get_width(&area));
    cJSON_AddNumberToObject(item, "h", lv_area_get_height(&area));
    cJSON_AddBoolToObject(item, "checked", lv_obj_has_state(target, LV_STATE_CHECKED));
    cJSON_AddBoolToObject(item, "enabled", !lv_obj_has_state(target, LV_STATE_DISABLED));
    cJSON_AddItemToArray(q->items, item);
    return false;
}

/* Topmost first: children in reverse order, then the object itself. True: a first-match query is done. */
static bool walk(query_t *q, lv_obj_t *obj)
{
    if (lv_obj_is_hidden(obj)) {
        return false;
    }
    for (int32_t i = (int32_t)lv_obj_get_child_count(obj) - 1; i >= 0; i--) {
        if (walk(q, lv_obj_get_child(obj, i))) {
            return true;
        }
    }
    if (lv_obj_has_class(obj, &lv_buttonmatrix_class)) {
        const lv_buttonmatrix_t *keys = (const lv_buttonmatrix_t *)obj;
        lv_area_t at;
        lv_obj_get_coords(obj, &at);
        for (uint32_t i = 0; i < keys->btn_cnt; i++) {
            if (lv_buttonmatrix_has_button_ctrl(obj, i, LV_BUTTONMATRIX_CTRL_HIDDEN)) {
                continue;
            }
            lv_area_t key = keys->button_areas[i];
            lv_area_move(&key, at.x1, at.y1);
            if (add(q, obj, lv_buttonmatrix_get_button_text(obj, i), key, obj)) {
                return true;
            }
        }
        return false;
    }
    lv_area_t area;
    if (lv_obj_check_type(obj, &lv_label_class)) {
        lv_obj_get_coords(obj, &area);
        return add(q, tappable(obj), lv_label_get_text(obj), area, obj);
    }
    if (q->name && name_of(obj)) {   /* a named widget that shows no text: a slider, an image */
        lv_obj_get_coords(obj, &area);
        return add(q, obj, "", area, obj);
    }
    return false;
}

static void run(query_t *q, const char *selector)
{
#if CONFIG_MUSE_CHARM_TAILNET
    if (muse_settings_private_screen()) return;
#endif
    if (!strncmp(selector, "text=", 5)) {
        q->text = selector + 5;
    } else if (!strncmp(selector, "name=", 5)) {
        q->name = selector + 5;
    }
    lv_display_t *d = lv_display_get_default();
    lv_obj_t *const layers[] = { lv_display_get_layer_sys(d), lv_display_get_layer_top(d),
                                 lv_display_get_screen_active(d) };
    for (size_t i = 0; i < sizeof(layers) / sizeof(layers[0]); i++) {
        if (layers[i]) {
            lv_obj_update_layout(layers[i]);   /* what was just built has its place before the next frame */
            if (walk(q, layers[i])) {
                return;
            }
        }
    }
}

void muse_ui_query_print(const char *selector)
{
    query_t q = { .items = cJSON_CreateArray() };
    run(&q, selector);
    cJSON *reply = cJSON_CreateObject();
    lv_display_t *d = lv_display_get_default();
    cJSON_AddNumberToObject(reply, "w", lv_display_get_horizontal_resolution(d));
    cJSON_AddNumberToObject(reply, "h", lv_display_get_vertical_resolution(d));
    cJSON_AddItemToObject(reply, "items", q.items);
    char *json = cJSON_PrintUnformatted(reply);
    if (json) {
        printf("@ui %s\n", json);
        cJSON_free(json);
    }
    fflush(stdout);
    cJSON_Delete(reply);
}

bool muse_ui_query_point(const char *selector, int *x, int *y)
{
    query_t q = { 0 };
    run(&q, selector);
    if (!q.found) {
        return false;
    }
    *x = (q.first.x1 + q.first.x2) / 2;
    *y = (q.first.y1 + q.first.y2) / 2;
    return true;
}

bool muse_ui_query_scroll(const char *selector)
{
    query_t q = { 0 };
    run(&q, selector);
    if (!q.found) {
        q.in_lists = true;
        run(&q, selector);
    }
    if (!q.found) {
        return false;
    }
    lv_obj_scroll_to_view_recursive(q.shown, LV_ANIM_OFF);
    return true;
}

const char *muse_ui_query_tap(const char *selector, int *x, int *y)
{
    query_t q = { 0 };
    if (muse_ui_query_scroll(selector)) {
        run(&q, selector);
    }
    if (!q.found) {
        return "missing";
    }
    if (lv_obj_has_state(q.found, LV_STATE_DISABLED)) {
        return "disabled";
    }
    lv_point_t at = { (q.first.x1 + q.first.x2) / 2, (q.first.y1 + q.first.y2) / 2 };
    lv_display_t *d = lv_display_get_default();
    lv_obj_t *hit = lv_indev_search_obj(lv_display_get_layer_sys(d), &at);
    if (!hit) hit = lv_indev_search_obj(lv_display_get_layer_top(d), &at);
    if (!hit) hit = lv_indev_search_obj(lv_display_get_screen_active(d), &at);
    if (!within(hit, q.found)) {
        return "covered";
    }
    *x = at.x;
    *y = at.y;
    return NULL;
}

/* The topmost text field that shows, or NULL. */
static lv_obj_t *field_in(lv_obj_t *obj)
{
    if (lv_obj_is_hidden(obj)) {
        return NULL;
    }
    if (lv_obj_has_class(obj, &lv_textarea_class)) {
        return lv_obj_is_visible(obj) ? obj : NULL;
    }
    lv_obj_t *field = NULL;
    for (int32_t i = (int32_t)lv_obj_get_child_count(obj) - 1; i >= 0 && !field; i--) {
        field = field_in(lv_obj_get_child(obj, i));
    }
    return field;
}

bool muse_ui_query_set_text(const char *text)
{
    lv_obj_t *field = field_in(lv_screen_active());
    if (!field) {
        return false;
    }
    lv_textarea_set_text(field, text);
    return true;
}

int muse_ui_query_animations(void)
{
    int n = 0;
    lv_anim_t *a;
    LV_LL_READ(&LV_GLOBAL_DEFAULT()->anim_state.anim_ll, a) {
        n += lv_anim_get_repeat_count(a) != LV_ANIM_REPEAT_INFINITE;
    }
    return n;
}

bool muse_ui_query_touching(void)
{
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
            return true;
        }
    }
    return muse_touch_bench_pressing();   /* armed, and not read yet */
}

/* A list let go of glides on without an animation. */
static bool gliding(void)
{
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_scroll_obj(indev)) return true;
    }
    return false;
}

bool muse_ui_query_idle(void)
{
    return !muse_ui_query_animations() && !muse_ui_query_touching() && !gliding();
}
