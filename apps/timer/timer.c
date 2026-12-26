/* A countdown from a preset or a custom time. The charm keeps it, so it goes on after the app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"timer\",\"title\":\"Timer\",\"icon\":\"clock\",\"color\":\"yellow\","
                "\"description\":\"Count down from a preset or your own time.\",\"uses\":[\"speaker\"]}");

enum { PRESETS, CUSTOM, COUNTING, OVER };
enum { TICK = 1 };
enum { TICK_MS = 250, RING_TICKS = 16, RINGS = 8 };   /* three notes every 4 s for half a minute, as the charm's alert */

static const int minutes[] = {1, 3, 5, 10};

/* total_ms: the last timer's, 0 before the first. left_ms: a timer that's paused, or what the running one started with; 0: none. */
typedef struct {
    int32_t version, total_ms, left_ms;
} state_t;

static state_t state = {.version = 1}, saved;
static int screen, running, load_op, save_op, ring_ticks;
static int presets, preset[4], custom, picker, wheels[3], ring;
static charm_clock_t face;
static charm_action_t left, right, confirm;

static void show_left(void)
{
    int left_ms = running ? sys_kept() : state.left_ms;
    charm_clock_show(&face, screen == OVER ? state.total_ms : left_ms, 1);
    charm_ring_left(ring, left_ms, state.total_ms);
}

static void draw(void)
{
    int counting = !load_op && (screen == COUNTING || screen == OVER);
    int lit = counting && !face.dim;
    ui_set(presets, P_HIDDEN, screen != PRESETS);
    ui_set(picker, P_HIDDEN, screen != CUSTOM);
    ui_set(ring, P_HIDDEN, !lit);
    ui_set(face.time, P_HIDDEN, !counting);
    ui_set(face.title, P_HIDDEN, !counting);
    ui_set(left.button, P_HIDDEN, !lit);
    ui_set(right.button, P_HIDDEN, !lit);
    ui_set_text(face.title, P_TEXT, screen == OVER ? "Time's Up" : running ? "Timer" : "Paused");
    ui_set_text(left.label, P_TEXT, screen == OVER ? MUSE_CHARM_ICON_RESTART_ALT : MUSE_CHARM_ICON_CLOSE);
    ui_set_text(right.label, P_TEXT, screen == OVER ? MUSE_CHARM_ICON_CHECK : running ? MUSE_CHARM_ICON_PAUSE : MUSE_CHARM_ICON_PLAY_ARROW);
    show_left();
}

static void save(void)
{
    if (!load_op) charm_save(&save_op, &saved, &state, sizeof state);
}

static void show(int next)
{
    screen = next;
    sys_ambient(running);
    draw();
}

static void run(int left_ms)
{
    state.left_ms = left_ms;
    running = sys_keep(KEEP_COUNTDOWN, left_ms, "Time's Up") >= 0;
    show(COUNTING);
}

static void start(int total_ms)
{
    state.total_ms = total_ms;
    run(total_ms);
}

static void halt(int left_ms, int next)
{
    state.left_ms = left_ms;
    running = 0;
    sys_keep(KEEP_NONE, 0, "");
    save();
    show(next);
}

static void sound(int on)
{
    ring_ticks = on ? RINGS * RING_TICKS : 0;
    sys_keep_awake(on);
}

static void tick(void)
{
    if (running) {
        if (sys_kept() > 0) {
            show_left();
        } else {
            halt(0, OVER);
            sound(1);
        }
    }
    if (ring_ticks) {
        static const charm_note_t NOTES[] = {{1047, 130}, {1047, 130}, {1047, 130}, {1568, 500}};
        if (ring_ticks % RING_TICKS == 0) charm_play(NOTES, 4);
        if (!--ring_ticks) sound(0);
    }
}

static int picked(void)
{
    int s = 0;
    for (int i = 0; i < 3; i++) s = s * 60 + ui_get(wheels[i], P_SELECTED);
    return s * 1000;
}

static void open_picker(void)
{
    for (int i = 2, s = state.total_ms ? state.total_ms / 1000 : 5 * 60; i >= 0; i--, s /= 60) ui_set(wheels[i], P_SELECTED, s % 60);
    charm_enable(confirm, picked());
    show(CUSTOM);
}

static void press(int button)
{
    if (screen == CUSTOM) {
        if (button == confirm.button && picked()) start(picked());
    } else if (screen == PRESETS && button == right.button) {
        if (state.total_ms) start(state.total_ms);   /* the last one again */
    } else if (button == right.button) {
        if (running) {
            tick();
            if (!running) return;   /* it was over by now, and says so */
        }
        if (screen == OVER) show(PRESETS);
        else if (running) halt(sys_kept(), COUNTING);
        else run(state.left_ms);
    } else if (button == left.button) {
        if (screen == OVER) start(state.total_ms);
        else halt(0, PRESETS);
    } else if (button == custom) {
        open_picker();
    } else {
        for (int i = 0; i < 4; i++) {
            if (button == preset[i]) start(minutes[i] * 60000);
        }
    }
}

static void back(void)
{
    if (screen == CUSTOM) show(PRESETS);
    else sys_exit();
}

static void build_presets(void)
{
    presets = charm_box(0, 240, 240);
    ui_set_text(charm_label(presets, FONT_BODY, -84), P_TEXT, "Timer");
    static const char *const text[] = {"1 min", "3 min", "5 min", "10 min"};
    for (int i = 0; i < 5; i++) {
        charm_action_t a = i < 4 ? charm_action(i % 2 ? 46 : -46, i / 2 * 52 - 40, 88, 0) : charm_action(0, 64, 180, 0);
        ui_set_parent(a.button, presets);
        ui_set_text(a.label, P_TEXT, i < 4 ? text[i] : "Custom");
        *(i < 4 ? &preset[i] : &custom) = a.button;
    }
}

static void build_picker(void)
{
    picker = charm_box(0, 240, 240);
    static const char *const units[] = {"hr", "min", "sec"};
    char options[60 * 3], *p = options;
    for (int i = 0; i < 60; i++) {
        p = charm_two_digits(p, i);
        *p++ = i < 59 ? '\n' : 0;
    }
    for (int i = 0; i < 3; i++) {
        int x = 62 * (i - 1);
        int unit = charm_label(picker, FONT_BODY, 0);
        ui_align(unit, ALIGN_CENTER, charm_px(x), charm_px(-84));
        ui_set(unit, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
        ui_set_text(unit, P_TEXT, units[i]);
        int wheel = wheels[i] = ui_create(W_ROLLER, picker);
        ui_set(wheel, P_WIDTH, charm_px(58));
        ui_set(wheel, P_BG_OPA, 0);
        ui_set(wheel, P_TEXT_FONT, FONT_DISPLAY);
        ui_set(wheel, P_TEXT_COLOR, MUSE_CHARM_SURFACE_HIGH);
        ui_style(wheel, PART_SELECTED, P_BG_OPA, 0);
        ui_style(wheel, PART_SELECTED, P_TEXT_FONT, FONT_DISPLAY);
        ui_style(wheel, PART_SELECTED, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
        if (!i) options[24 * 3 - 1] = 0;   /* hours, to 23 */
        ui_set_text(wheel, P_OPTIONS, options);
        options[24 * 3 - 1] = '\n';
        ui_set(wheel, P_INFINITE, 1);
        ui_set(wheel, P_VISIBLE_ROWS, 3);
        ui_align(wheel, ALIGN_CENTER, charm_px(x), charm_px(-12));
        ui_on(wheel, UI_VALUE_CHANGED);
    }
    confirm = charm_icon_action(0, 84, 56, 1);
    ui_set(confirm.button, P_WIDTH, charm_px(132));   /* as in Settings' pickers */
    ui_set_parent(confirm.button, picker);
    ui_set_text(confirm.label, P_TEXT, MUSE_CHARM_ICON_CHECK);
}

/* Goes on from what was saved, and from the time the charm kept while the app was closed. */
static void restore(int size)
{
    load_op = 0;
    if (size == sizeof(saved) && saved.version == 1 && saved.total_ms > 0 && saved.left_ms >= 0) state = saved;
    else saved = state;
    int kept = sys_kept();
    if (kept > state.total_ms) state.total_ms = kept;
    running = kept > 0;
    if (!kept) halt(0, state.total_ms ? OVER : PRESETS);   /* over, and the charm said so */
    else show(running || state.left_ms ? COUNTING : PRESETS);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    build_presets();
    build_picker();
    ring = charm_ring(360);
    face = charm_clock(-36);
    left = charm_icon_action(-36, 44, 60, 0);
    right = charm_icon_action(36, 44, 60, 1);
    sys_timer(TICK, TICK_MS, 1);
    screen = COUNTING;   /* until what was saved is here: nothing to tap, nothing drawn */
    load_op = state_local_load(&saved, sizeof(saved));
    if (load_op < 0) restore(0);
    else draw();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    charm_saved(&save_op, type, a, b);
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    if (ring_ticks && (button || type == EV_TOUCH_DOWN || type == EV_UI)) {
        sound(0);
        if (button) return;   /* that press is only for the ringing */
    }
    if (type == EV_DONE && a == load_op) restore(b);
    else if (charm_back(type, a, button)) back();
    else if (type == EV_TIMER && a == TICK) tick();
    else if (type == EV_SCREEN) {
        if (a != 1) save();
        charm_clock_dim(&face, a == 2);
        draw();
    } else if (load_op) return;
    else if (button == BUTTON_PRIMARY) press(screen == CUSTOM ? confirm.button : right.button);
    else if (tapped) press(tapped);
    else if (type == EV_UI && b == UI_VALUE_CHANGED) charm_enable(confirm, picked());
}
