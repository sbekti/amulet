/* Pads that each play a short sound (docs/superpowers/specs/2026-12-23-sampler-design.md). */
#include "../../esp32/components/muse_apps/sdk/charm.h"
#include "icons.h"
#ifndef APP_ID   /* a private build has sounds of its owner's (tools/amulet/sampler/convert.py) */
#define APP_ID "sampler"
#define SOUNDS "samples.h"
#endif
#include SOUNDS

#define MANIFEST(json) GADGET_MANIFEST(json)   /* with APP_ID in place */
MANIFEST("{\"api\":\"1.11\",\"name\":\"" APP_ID "\",\"title\":\"Sampler\",\"icon\":\"pads\",\"color\":\"purple\","
         "\"description\":\"Pads that play a horn, a rimshot and other short sounds.\"}");

enum { COUNT = sizeof PADS / sizeof PADS[0], COLUMNS = 2, GAP = 4, PAD_W = 88, PAD_H = 64, TITLE_H = 54, ROWS = (COUNT + COLUMNS - 1) / COLUMNS,
       ROWS_SEEN = 5 /* at most */, SPARE = 2, ROWS_KEPT = ROWS_SEEN + 2 * SPARE, CELLS = COUNT < COLUMNS * ROWS_KEPT ? COUNT : COLUMNS * ROWS_KEPT, MUTED = 1, MUTED_MS = 3000,
       HOLD = 2, HOLD_MS = 2000 - 400 /* until UI_LONG_PRESSED */,
       PADS_MAX = 60 };

/* The owner's order, by the pads' names: another build can have other pads. */
typedef struct {
    unsigned version, count, names[PADS_MAX];
} state_t;
_Static_assert(COUNT <= PADS_MAX, "the order of so many pads can't be saved");

/* The pads on the screen and just around it. One that scrolled away becomes the next to come, so any number of pads takes the memory
 * and the time of these. Place p is always in cells[p % CELLS]. */
typedef struct {
    int button, icon, label;
    int place, color, ringed;   /* as it shows. place -1: nothing yet */
    art_t art;
} cell_t;
static cell_t cells[CELLS];
static int order[COUNT];        /* the pad in each place */
static int playing = -1, op;    /* the lit pad and its sound */
static int muted = -1;          /* the pad that says so */
static int moving = -1, title;  /* the pad that a tap gives a new place, and what says so */
static int list, box, held, held_at; /* the pad that may start to move, and where the list was then */
static int at, down, still;     /* where the list is, whether a finger is on it, and for how many frames it hasn't moved */
static state_t state = {.version = 1}, saved;
static int load_op, save_op;

/* The pad in that place, as it looks now. Sets only what may differ: each call takes a third of a millisecond. */
static void show(int place)
{
    cell_t *c = &cells[place % CELLS];
    int pad = order[place], color = pad == playing ? MUSE_CHARM_PRIMARY_CONTAINER : MUSE_CHARM_SURFACE, ringed = pad == moving;
    art_t art = PADS[pad].art ? *PADS[pad].art : icon_for(PADS[pad].icon);
    if (c->place != place) ui_align(c->button, ALIGN_TOP_LEFT, charm_px(place % COLUMNS * (PAD_W + GAP)), charm_px(place / COLUMNS * (PAD_H + GAP)));
    if (c->color != color) ui_set(c->button, P_BG_COLOR, color);
    if (c->ringed != ringed) {
        ui_set(c->button, P_BORDER_COLOR, MUSE_CHARM_PRIMARY);
        ui_set(c->button, P_BORDER_WIDTH, ringed ? charm_px(2) : 0);
    }
    if (c->art.columns != art.columns) ui_set(c->icon, P_WIDTH, art.columns * ART_SCALE);
    if (c->art.rows != art.rows) ui_set(c->icon, P_HEIGHT, art.rows * ART_SCALE);
    if (c->art.cells != art.cells || c->color != color) draw_art(c->icon, art, color);
    ui_set_text(c->label, P_TEXT, pad == muted ? "Muted" : PADS[pad].name);
    c->place = place;
    c->color = color;
    c->ringed = ringed;
    c->art = art;
}

/* Keeps the rows on the screen, and the next ones on each side: a fast flick passes a row a frame. */
static void scroll(void)
{
    at = ui_get(list, P_SCROLL_Y);
    int first = (at - charm_px(TITLE_H)) / charm_px(PAD_H + GAP) - SPARE;
    if (first > ROWS - ROWS_KEPT) first = ROWS - ROWS_KEPT;
    if (first < 0) first = 0;
    for (int place = first * COLUMNS; place < COUNT && place < first * COLUMNS + CELLS; place++) {
        if (cells[place % CELLS].place != place) show(place);
    }
}

/* That pad, if it is among them, or all (-1). */
static void draw(int pad)
{
    for (int i = 0; i < CELLS; i++) {
        if (pad < 0 || order[cells[i].place] == pad) show(cells[i].place);
    }
}

static void light(int pad)
{
    int before = playing;
    playing = pad;
    if (before >= 0) draw(before);
    if (pad >= 0) draw(pad);
}

static void say_muted(int pad)
{
    int before = muted;
    muted = pad;
    if (before >= 0) draw(before);
    if (pad < 0) return;
    draw(pad);
    sys_timer(MUTED, MUTED_MS, 0);
}

static void play(int pad)
{
    int result = sound_play(PADS[pad].opus, PADS[pad].opus_size);
    say_muted(result == ERR_DENIED ? pad : -1);
    if (result < 0) return;
    op = result;
    light(pad);
}

/* The pad in one place to another. Those between make room. */
static void shift(int from, int to)
{
    int pad = order[from], step = to > from ? 1 : -1;
    for (; from != to; from += step) order[from] = order[from + step];
    order[to] = pad;
}

static int place_of(int pad)
{
    int place = 0;
    while (order[place] != pad) place++;
    return place;
}

static unsigned hash_of(int pad)
{
    unsigned hash = 0;
    for (const char *c = PADS[pad].name; *c; c++) hash = hash * 31 + (unsigned char)*c;
    return hash;
}

static void save(void)
{
    state.count = COUNT;
    for (int i = 0; i < COUNT; i++) state.names[i] = hash_of(order[i]);
    charm_save(&save_op, &saved, &state, sizeof state);
}

/* The saved order. Pads that it doesn't know go where the build has them. */
static void restore(int size)
{
    load_op = 0;
    if (size != sizeof saved || saved.version != 1 || saved.count > PADS_MAX) return;
    int known = 0;
    for (unsigned i = 0; i < saved.count; i++) {
        int from = known;
        while (from < COUNT && hash_of(order[from]) != saved.names[i]) from++;
        if (from < COUNT) shift(from, known++);
    }
    for (int i = known; i < COUNT; i++) shift(i, order[i] < i ? order[i] : i);
    draw(-1);
}

/* Held for 2 seconds, so that playing never does it, a pad waits for a tap on the pad whose place it takes, as in the apps menu. -1: none does. */
static void move(int pad)
{
    int before = moving;
    moving = pad;
    if (before >= 0) {
        draw(before);
        ui_delete(title);
    }
    if (pad < 0) return;
    draw(pad);
    title = charm_shape(UI_ROOT, 240, 48, 0, MUSE_CHARM_BACKGROUND);
    ui_align(title, ALIGN_TOP_MID, 0, 0);
    char text[40];   /* convert.py refuses names that a pad has no room for, and those are shorter */
    *charm_add_text(charm_add_text(text, "Move "), PADS[pad].name) = 0;
    ui_set_text(charm_label(title, FONT_BODY, 0), P_TEXT, text);
}

static void tap(int pad)
{
    if (moving < 0) {
        play(pad);
    } else if (pad != moving) {   /* the hold's own end is a tap too */
        shift(place_of(moving), place_of(pad));
        move(-1);
        draw(-1);
        save();
    }
}

static void add_cell(int cell, int look, int pressed, int text)
{
    int button = ui_create(W_OBJ, box), icon = ui_create(W_PLOT, button), label = ui_create(W_LABEL, button);   /* a button's pressed color would not be under its icon */
    ui_style_add(button, look, PART_MAIN);
    ui_style_add(button, pressed, STATE_PRESSED);
    ui_set(button, P_WIDTH, charm_px(PAD_W));
    ui_set(button, P_HEIGHT, charm_px(PAD_H));
    ui_set(button, P_SCROLLABLE, 0);
    ui_on(button, CHARM_TAP | UI_LONG_PRESSED | UI_RELEASED);
    ui_align(icon, ALIGN_CENTER, 0, charm_px(-10));
    ui_style_add(label, text, PART_MAIN);
    ui_align(label, ALIGN_CENTER, 0, charm_px(18));
    cells[cell] = (cell_t){.button = button, .icon = icon, .label = label, .place = -1, .color = -1};
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    int look = ui_style_create(), pressed = ui_style_create(), text = ui_style_create();
    ui_style_set(look, P_RADIUS, charm_px(20));
    ui_style_set(look, P_PAD_ALL, 0);
    ui_style_set(look, P_BG_COLOR, MUSE_CHARM_SURFACE);
    ui_style_set(pressed, P_BORDER_COLOR, MUSE_CHARM_OUTLINE);
    ui_style_set(pressed, P_BORDER_WIDTH, charm_px(1));
    ui_style_set(text, P_TEXT_FONT, FONT_BODY);
    ui_style_set(text, P_TEXT_LETTER_SPACE, 1);
    ui_style_set(text, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    int width = COLUMNS * (PAD_W + GAP) - GAP;
    list = charm_list("Sampler");
    box = charm_box(0, width, ROWS * (PAD_H + GAP) - GAP);
    ui_set(list, P_WIDTH, charm_px(width));   /* a scroll redraws all of the list */
    ui_set_parent(box, list);
    ui_set(box, P_CLICKABLE, 0);   /* a finger between the pads is on the list, which says so */
    ui_on(list, CHARM_TAP | UI_RELEASED | UI_SCROLL_END);
    for (int i = 0; i < COUNT; i++) order[i] = i;
    for (int i = 0; i < CELLS; i++) add_cell(i, look, pressed, text);
    scroll();
    sys_frame_rate(0);
    load_op = state_local_load(&saved, sizeof saved);
    if (load_op < 0) restore(0);
}

/* From a touch until the list rests. A touch that the charm takes away has no release: 10 seconds then do. */
GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms;
    int before = at;
    scroll();
    still = at == before ? still + 1 : 0;
    if (still >= (down ? 300 : 4)) sys_frame_rate(0);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    charm_saved(&save_op, type, a, b);
    if (type == EV_UI && (b == UI_PRESSED || b == UI_RELEASED)) {
        down = b == UI_PRESSED;
        still = 0;
        sys_frame_rate(30);
    }
    if (type == EV_UI && b == UI_SCROLL_END) scroll();
    if (button == BUTTON_PRIMARY) sound_stop();
    else if (charm_back(type, a, button)) {
        if (moving >= 0) move(-1);
        else sys_exit();
    }
    else if (type == EV_DONE && a == load_op) restore(b);
    else if (type == EV_DONE && a == op) light(-1);
    else if (type == EV_TIMER && a == MUTED) say_muted(-1);
    else if (type == EV_TIMER && a == HOLD) {
        if (ui_get(list, P_SCROLL_Y) == held_at) move(held);
    } else if (type == EV_GESTURE || (type == EV_UI && b == UI_RELEASED)) sys_timer_stop(HOLD);
    else if (tapped || (type == EV_UI && b == UI_LONG_PRESSED)) {
        for (int i = 0; i < CELLS; i++) {
            if (cells[i].button != a) continue;
            if (tapped) tap(order[cells[i].place]);
            else if (moving < 0 && !load_op) {
                held = order[cells[i].place];
                held_at = ui_get(list, P_SCROLL_Y);
                sys_timer(HOLD, HOLD_MS, 0);
            }
        }
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (save_op < 0) save();   /* the last one failed */
}
