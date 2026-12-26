/* A stopwatch with laps. The charm keeps the time, so it goes on after the app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"stopwatch\",\"title\":\"Stopwatch\",\"icon\":\"timer\",\"color\":\"mint\","
                "\"description\":\"Time something, lap by lap.\"}");

enum { TICK = 1 };
enum { LAPS = 60 };   /* the latest, as many as a checkpoint holds */

/* time_ms: when stopped, or what the running one started from. */
typedef struct {
    int32_t version, time_ms, count, laps[LAPS];   /* laps: each one's end, the oldest first */
} state_t;

static state_t state = {.version = 1}, saved;
static int running, asks, load_op, save_op, box, cents, laps, list;
static charm_clock_t face;
static charm_action_t left, right;

static int kept_laps(void) { return state.count < LAPS ? state.count : LAPS; }

static int now(void)
{
    int ms = running ? sys_kept() : state.time_ms;
    return ms > 0 ? ms : 0;
}

static char *put_cents(char *s, int ms)
{
    *s++ = '.';
    return charm_two_digits(s, ms / 10 % 100);
}

static void show_time(void)
{
    int ms = now();
    char text[4];
    charm_clock_show(&face, ms, 0);
    if (face.dim) return;
    *put_cents(text, ms) = 0;
    ui_set_text(cents, P_TEXT, text);
}

static void show_laps(void)
{
    static char text[LAPS * 28];
    char *p = text;
    for (int i = kept_laps() - 1; i >= 0; i--) {
        int ms = state.laps[i] - (i ? state.laps[i - 1] : 0);
        if (i || state.count <= LAPS) {   /* a forgotten lap's end is where the oldest kept one began */
            p = charm_two_digits(charm_add_text(p, "Lap "), state.count - kept_laps() + i + 1);
            p = charm_add_text(p, "   ");
            p = put_cents(charm_time(p, ms / 1000), ms);
            *p++ = '\n';
        }
    }
    *(p > text ? p - 1 : p) = 0;
    ui_set_text(list, P_TEXT, text);
    ui_scroll_to(laps, 0, 0, 0);
}

static void draw(void)
{
    int dim = face.dim;
    ui_set(cents, P_HIDDEN, dim);
    ui_set(laps, P_HIDDEN, dim);
    ui_set(left.button, P_HIDDEN, dim);
    ui_set(right.button, P_HIDDEN, dim);
    ui_set_text(face.title, P_TEXT, dim ? "Stopwatch" : asks ? "Reset Laps?" : "");
    charm_enable(left, running || state.time_ms);
    ui_set(left.label, P_TEXT_FONT, asks ? FONT_ICON : FONT_BODY);
    ui_set(right.label, P_TEXT_FONT, asks ? FONT_ICON : FONT_BODY);
    ui_set_text(left.label, P_TEXT, running ? "Lap" : asks ? MUSE_CHARM_ICON_CLOSE : "Reset");
    ui_set_text(right.label, P_TEXT, running ? "Stop" : asks ? MUSE_CHARM_ICON_CHECK : "Start");
    sys_frame_rate(running && !dim ? 20 : 0);
    sys_ambient(running);
    show_time();
}

static void save(void)
{
    if (!load_op) charm_save(&save_op, &saved, &state, sizeof state);
}

static void start_stop(void)
{
    state.time_ms = now();
    running = sys_keep(running ? KEEP_NONE : KEEP_STOPWATCH, state.time_ms, "") >= 0 && !running;
    if (!running) save();
    draw();
}

static void ask(int on)
{
    asks = on;
    draw();
}

static void reset(void)
{
    state.time_ms = state.count = 0;
    save();
    show_laps();
    ask(0);
}

static void lap_reset(void)
{
    if (!running) {
        if (state.count) ask(!asks);   /* the laps would be gone for good */
        else reset();
    } else {
        if (state.count >= LAPS) {
            for (int i = 1; i < LAPS; i++) state.laps[i - 1] = state.laps[i];
        }
        state.count++;
        state.laps[kept_laps() - 1] = now();
        show_laps();
    }
}

/* Goes on from what was saved, and from the time the charm kept while the app was closed. */
static void restore(int size)
{
    load_op = 0;
    if (size == sizeof(saved) && saved.version == 1 && saved.time_ms >= 0 && saved.count >= 0) state = saved;
    else saved = state;
    running = sys_kept() >= 0;
    show_laps();
    draw();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    face = charm_clock(-64);
    box = charm_box(-64, 220, 44);   /* the time and its hundredths, centred together on one baseline */
    ui_set(box, P_LAYOUT, LAYOUT_FLEX);
    ui_set(box, P_FLEX_FLOW, FLEX_ROW);
    ui_set(box, P_FLEX_MAIN_PLACE, PLACE_CENTER);
    ui_set(box, P_FLEX_CROSS_PLACE, PLACE_END);
    ui_set(box, P_FLEX_TRACK_PLACE, PLACE_CENTER);
    ui_set(box, P_PAD_COLUMN, charm_px(2));
    ui_set_parent(face.time, box);
    cents = charm_label(box, FONT_HEADLINE, 0);
    ui_set(cents, P_TRANSLATE_Y, charm_px(4));
    ui_set(cents, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    laps = charm_box(2, 200, 62);   /* four of them */
    ui_set(laps, P_SCROLLABLE, 1);
    ui_set(laps, P_SCROLL_DIR, DIR_VER);
    list = charm_label(laps, FONT_BODY, 0);
    ui_align(list, ALIGN_TOP_MID, 0, 0);
    ui_set(list, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    left = charm_action(-46, 76, 88, 0);
    right = charm_action(46, 76, 88, 1);
    sys_timer(TICK, 1000, 1);
    draw();
    load_op = state_local_load(&saved, sizeof(saved));
    if (load_op < 0) restore(0);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms;
    show_time();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    charm_saved(&save_op, type, a, b);
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    if (type == EV_DONE && a == load_op) restore(b);
    else if (charm_back(type, a, button)) {
        if (asks) ask(0);
        else sys_exit();
    } else if (type == EV_TIMER && a == TICK) show_time();   /* the dim look has no frames */
    else if (type == EV_SCREEN) {
        if (a != 1) save();
        charm_clock_dim(&face, a == 2);
        ask(0);
    } else if (load_op) return;
    else if (button == BUTTON_PRIMARY || tapped == right.button) {
        if (asks) reset();
        else start_stop();
    } else if (tapped == left.button) lap_reset();
}
