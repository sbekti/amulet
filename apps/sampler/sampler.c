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

enum { COUNT = sizeof PADS / sizeof PADS[0], COLUMNS = 2, GAP = 4, PAD_W = 88, PAD_H = 64, MUTED = 1, MUTED_MS = 3000 };

static charm_action_t pads[COUNT];
static int icons[COUNT];
static int playing = -1, op;    /* the lit pad and its sound */
static int muted = -1;          /* the pad that says so */

static void draw(int pad)
{
    int color = pad == playing ? MUSE_CHARM_PRIMARY_CONTAINER : MUSE_CHARM_SURFACE;
    ui_set(pads[pad].button, P_BG_COLOR, color);
    if (!PADS[pad].png) draw_icon(icons[pad], PADS[pad].icon, color);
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

static void add_pad(int box, int pad, int look, int text)
{
    charm_action_t a = {ui_create(W_BUTTON, box), 0};
    ui_style_add(a.button, look, PART_MAIN);
    ui_set(a.button, P_WIDTH, charm_px(PAD_W));
    ui_set(a.button, P_HEIGHT, charm_px(PAD_H));
    ui_align(a.button, ALIGN_TOP_LEFT, charm_px(pad % COLUMNS * (PAD_W + GAP)), charm_px(pad / COLUMNS * (PAD_H + GAP)));
    ui_on(a.button, CHARM_TAP);
    icons[pad] = ui_create(PADS[pad].png ? W_IMAGE : W_PLOT, a.button);
    if (PADS[pad].png) {
        ui_image_set(icons[pad], PADS[pad].png, PADS[pad].png_size);
    } else {
        ui_set(icons[pad], P_WIDTH, ICON);
        ui_set(icons[pad], P_HEIGHT, ICON);
        draw_icon(icons[pad], PADS[pad].icon, MUSE_CHARM_SURFACE);
    }
    ui_align(icons[pad], ALIGN_CENTER, 0, charm_px(-10));
    a.label = ui_create(W_LABEL, a.button);
    ui_style_add(a.label, text, PART_MAIN);
    ui_align(a.label, ALIGN_CENTER, 0, charm_px(18));
    ui_set_text(a.label, P_TEXT, PADS[pad].name);
    pads[pad] = a;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    int look = ui_style_create(), text = ui_style_create();
    ui_style_set(look, P_RADIUS, charm_px(20));
    ui_style_set(look, P_PAD_ALL, 0);
    ui_style_set(look, P_BG_COLOR, MUSE_CHARM_SURFACE);
    ui_style_set(text, P_TEXT_FONT, FONT_BODY);
    ui_style_set(text, P_TEXT_LETTER_SPACE, 1);
    ui_style_set(text, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    int list = charm_list("Sampler"), width = COLUMNS * (PAD_W + GAP) - GAP, rows = (COUNT + COLUMNS - 1) / COLUMNS;
    int box = charm_box(0, width, rows * (PAD_H + GAP) - GAP);
    ui_set(list, P_WIDTH, charm_px(width));   /* a scroll redraws all of the list */
    ui_set_parent(box, list);
    for (int i = 0; i < COUNT; i++) add_pad(box, i, look, text);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    if (button == BUTTON_PRIMARY) sound_stop();
    else if (charm_back(type, a, button)) sys_exit();
    else if (type == EV_DONE && a == op) light(-1);
    else if (type == EV_TIMER && a == MUTED) say_muted(-1);
    else if (tapped) {
        for (int i = 0; i < COUNT; i++) {
            if (pads[i].button == tapped) play(i);
        }
    }
}
