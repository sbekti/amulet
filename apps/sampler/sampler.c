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

enum { COUNT = sizeof PADS / sizeof PADS[0], COLUMNS = 2, GAP = 4, PAD_W = 88, PAD_H = 64, MUTED = 1, MUTED_MS = 3000,
       HOLD = 2, HOLD_MS = 2000 - 400 /* until UI_LONG_PRESSED */,
       PADS_MAX = 60 };

/* The owner's order, by the pads' names: another build can have other pads. */
typedef struct {
    unsigned version, count, names[PADS_MAX];
} state_t;
_Static_assert(COUNT <= PADS_MAX, "the order of so many pads can't be saved");

static charm_action_t pads[COUNT];
static int icons[COUNT];
static art_t arts[COUNT];
static int order[COUNT];        /* the pad in each place */
static int playing = -1, op;    /* the lit pad and its sound */
static int muted = -1;          /* the pad that says so */
static int moving = -1, title;  /* the pad that a tap gives a new place, and what says so */
static int list, held, held_at; /* the pad that may start to move, and where the list was then */
static state_t state = {.version = 1}, saved;
static int load_op, save_op;

static void draw(int pad)
{
    int color = pad == playing ? MUSE_CHARM_PRIMARY_CONTAINER : MUSE_CHARM_SURFACE;
    ui_set(pads[pad].button, P_BG_COLOR, color);
    if (!PADS[pad].png) draw_art(icons[pad], arts[pad], color);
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
    if (muted >= 0) ui_set_text(pads[muted].label, P_TEXT, PADS[muted].name);
    muted = pad;
    if (pad < 0) return;
    ui_set_text(pads[pad].label, P_TEXT, "Muted");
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

static void set_place(int place)
{
    ui_align(pads[order[place]].button, ALIGN_TOP_LEFT, charm_px(place % COLUMNS * (PAD_W + GAP)), charm_px(place / COLUMNS * (PAD_H + GAP)));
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
    for (int i = 0; i < COUNT; i++) set_place(i);
}

/* Held for 2 seconds, so that playing never does it, a pad waits for a tap on the pad whose place it takes, as in the apps menu. -1: none does. */
static void move(int pad)
{
    if (moving >= 0) {
        ui_set(pads[moving].button, P_BORDER_WIDTH, 0);
        ui_delete(title);
    }
    moving = pad;
    if (pad < 0) return;
    ui_set(pads[pad].button, P_BORDER_COLOR, MUSE_CHARM_PRIMARY);
    ui_set(pads[pad].button, P_BORDER_WIDTH, charm_px(2));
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
        for (int i = 0; i < COUNT; i++) set_place(i);
        move(-1);
        save();
    }
}

static void add_pad(int box, int pad, int look, int pressed, int text)
{
    charm_action_t a = {ui_create(W_OBJ, box), 0};   /* a button's pressed color would not be under its icon */
    ui_style_add(a.button, look, PART_MAIN);
    ui_style_add(a.button, pressed, STATE_PRESSED);
    ui_set(a.button, P_WIDTH, charm_px(PAD_W));
    ui_set(a.button, P_HEIGHT, charm_px(PAD_H));
    ui_set(a.button, P_SCROLLABLE, 0);
    ui_on(a.button, CHARM_TAP | UI_LONG_PRESSED | UI_RELEASED);
    icons[pad] = ui_create(PADS[pad].png ? W_IMAGE : W_PLOT, a.button);
    if (PADS[pad].png) {
        ui_image_set(icons[pad], PADS[pad].png, PADS[pad].png_size);
    } else {
        arts[pad] = PADS[pad].art ? *PADS[pad].art : icon_for(PADS[pad].icon);
        ui_set(icons[pad], P_WIDTH, arts[pad].columns * ART_SCALE);
        ui_set(icons[pad], P_HEIGHT, arts[pad].rows * ART_SCALE);
        draw_art(icons[pad], arts[pad], MUSE_CHARM_SURFACE);
    }
    ui_align(icons[pad], ALIGN_CENTER, 0, charm_px(-10));
    a.label = ui_create(W_LABEL, a.button);
    ui_style_add(a.label, text, PART_MAIN);
    ui_align(a.label, ALIGN_CENTER, 0, charm_px(18));
    ui_set_text(a.label, P_TEXT, PADS[pad].name);
    pads[pad] = a;
    order[pad] = pad;
    set_place(pad);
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
    int width = COLUMNS * (PAD_W + GAP) - GAP, rows = (COUNT + COLUMNS - 1) / COLUMNS;
    list = charm_list("Sampler");
    int box = charm_box(0, width, rows * (PAD_H + GAP) - GAP);
    ui_set(list, P_WIDTH, charm_px(width));   /* a scroll redraws all of the list */
    ui_set_parent(box, list);
    for (int i = 0; i < COUNT; i++) add_pad(box, i, look, pressed, text);
    load_op = state_local_load(&saved, sizeof saved);
    if (load_op < 0) restore(0);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    charm_saved(&save_op, type, a, b);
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
        for (int i = 0; i < COUNT; i++) {
            if (pads[i].button != a) continue;
            if (tapped) tap(i);
            else if (moving < 0 && !load_op) {
                held = i;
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
