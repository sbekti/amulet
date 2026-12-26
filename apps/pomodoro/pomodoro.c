/* Focus for 25 minutes, then take a break. Each phase starts on request, and goes on after the app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"pomodoro\",\"title\":\"Pomodoro\",\"icon\":\"tomato\",\"color\":\"red\","
                "\"description\":\"Focus for 25 minutes, then take a break.\",\"uses\":[\"speaker\"]}");

enum { FOCUS, SHORT_BREAK, LONG_BREAK };
enum { TICK = 1 };
enum { NONE, RESET, SKIP };

static const int minutes[] = {25, 5, 15};
static const char *const names[] = {"Focus", "Short Break", "Long Break"};
static const char *const done[] = {"Focus Done", "Break Done", "Break Done"};

typedef struct {
    int32_t version, phase, completed, left_ms;
} session_t;

static session_t session = {1, FOCUS, 0, 25 * 60000}, saved;
static int running, confirm, load_op, save_op;   /* running: the charm keeps the time (sys_keep) */
static uint32_t chime_ms;
static int reminder;
static int ring, marks[4];
static charm_clock_t face;
static charm_action_t primary, reset, skip;

static int duration(int phase) { return minutes[phase] * 60000; }

static int valid(const session_t *s)
{
    return s->version == 1 && s->phase >= FOCUS && s->phase <= LONG_BREAK &&
           s->completed >= 0 && s->completed <= 4 && (s->completed == 4) == (s->phase == LONG_BREAK) &&
           s->left_ms > 0 && s->left_ms <= duration(s->phase);
}

static void advance(int completed)
{
    if (session.phase == FOCUS) {
        session.completed += completed;
        session.phase = session.completed == 4 ? LONG_BREAK : SHORT_BREAK;
    } else {
        if (session.phase == LONG_BREAK) session.completed = 0;
        session.phase = FOCUS;
    }
    session.left_ms = duration(session.phase);
}

static void chime(int up)
{
    static const charm_note_t DOWN[] = {{1047, 160}, {784, 160}, {523, 600}};
    static const charm_note_t UP[] = {{523, 140}, {784, 140}, {1047, 220}, {1047, 600}};
    if (up) charm_play(UP, 4);
    else charm_play(DOWN, 3);
}

static void countdown(void)
{
    charm_clock_show(&face, session.left_ms, 1);
    charm_ring_left(ring, session.left_ms, duration(session.phase));
}

static int started(void) { return running || session.left_ms < duration(session.phase); }

/* Beside the main button. A question puts X where its own button was, so a second tap there changes nothing. */
static void draw_side(charm_action_t side, int asks, const char *icon, int color)
{
    int answer = confirm && confirm != asks;
    ui_set(side.button, P_HIDDEN, face.dim);
    ui_set_text(side.label, P_TEXT, !confirm ? icon : answer ? MUSE_CHARM_ICON_CHECK : MUSE_CHARM_ICON_CLOSE);
    ui_set(side.button, P_BG_COLOR, answer ? color : MUSE_CHARM_SURFACE);
    ui_set(side.label, P_TEXT_COLOR, answer ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE);
}

static void draw(void)
{
    static const int colors[] = {0xff9385, 0x79dfbf, 0x91caff};
    int color = colors[session.phase];
    const char *title = names[session.phase];
    if (confirm == RESET) title = started() ? "Reset Timer?" : "Start Over?";
    if (confirm == SKIP) title = session.phase == FOCUS ? "Go to Break?" : "Go to Focus?";
    int dim = face.dim;
    ui_set_text(face.title, P_TEXT, title);
    ui_set(face.title, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : color);
    ui_set(ring, P_HIDDEN, dim);
    ui_style(ring, PART_INDICATOR, P_ARC_COLOR, color);
    for (int i = 0; i < 4; i++) {
        ui_set(marks[i], P_HIDDEN, dim);
        ui_set(marks[i], P_BG_COLOR, i < session.completed ? colors[FOCUS] : MUSE_CHARM_SURFACE_HIGH);
    }
    ui_set(primary.button, P_HIDDEN, dim || confirm);
    ui_set(primary.button, P_BG_COLOR, color);
    ui_set_text(primary.label, P_TEXT, running ? MUSE_CHARM_ICON_PAUSE : MUSE_CHARM_ICON_PLAY_ARROW);
    draw_side(reset, RESET, MUSE_CHARM_ICON_RESTART_ALT, color);
    draw_side(skip, SKIP, MUSE_CHARM_ICON_SKIP_NEXT, color);
    countdown();
}

static void back(void)
{
    if (!confirm) {
        sys_exit();
        return;
    }
    confirm = NONE;
    draw();
}

/* While it runs the charm keeps the time, so there is only something to save if the last one failed. */
static void save(void)
{
    if (!load_op && (!running || save_op < 0)) charm_save(&save_op, &saved, &session, sizeof session);
}

static void set_running(int on)
{
    if (sys_keep(on ? KEEP_COUNTDOWN : KEEP_NONE, session.left_ms, done[session.phase]) < 0) on = 0;
    running = on;
    confirm = NONE;
    sys_ambient(on);
    save();
    draw();
}

static void tick(void)
{
    uint32_t now = sys_millis();
    if (running) {
        session.left_ms = sys_kept();
        if (session.left_ms <= 0) {
            advance(1);
            set_running(0);
            chime(session.phase == FOCUS);
            reminder = 1;
            chime_ms = now;
        } else {
            countdown();
        }
    }
    if (reminder && now - chime_ms >= 60000) {
        reminder = 0;
        chime(session.phase == FOCUS);
    }
}

static void action(int button)
{
    reminder = 0;
    if (button == primary.button) {
        if (running) {
            tick();
            if (!running) return;
        }
        set_running(!running);
        return;
    }
    int asked = button == reset.button ? RESET : SKIP;
    if (!confirm) {
        if (asked == RESET && !started() && session.phase == FOCUS && !session.completed) return;
        confirm = asked;
        if (asked == RESET || started()) {
            draw();
            return;
        }
    } else if (asked == confirm) {
        back();
        return;
    }
    if (confirm == SKIP) advance(0);
    else if (started()) session.left_ms = duration(session.phase);
    else session = (session_t){1, FOCUS, 0, duration(FOCUS)};
    set_running(0);
}

/* Goes on from what was saved, and from the time the charm kept while the app was closed. */
static void restore(int size)
{
    load_op = 0;
    if (size == sizeof(saved) && valid(&saved)) session = saved;
    else saved = session;
    int kept = sys_kept();
    running = kept > 0;
    if (running) {
        session.left_ms = kept;
        sys_ambient(1);
        draw();
    } else if (!kept) {
        advance(1);   /* over while closed, and the charm said so */
        set_running(0);
    } else {
        draw();
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    ring = charm_ring(360);
    face = charm_clock(-36);
    for (int i = 0; i < 4; i++) {
        marks[i] = charm_shape(UI_ROOT, 7, 7, 4, MUSE_CHARM_SURFACE_HIGH);
        ui_align(marks[i], ALIGN_CENTER, charm_px(14 * i - 21), charm_px(-8));
    }
    primary = charm_icon_action(0, 44, 60, 1);
    reset = charm_icon_action(-62, 44, 48, 0);
    skip = charm_icon_action(62, 44, 48, 0);
    sys_timer(TICK, 250, 1);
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
    if (type == EV_DONE && a == load_op) {
        restore(b);
    } else if (charm_back(type, a, button)) {
        back();
    } else if (type == EV_TIMER && a == TICK) {
        tick();
    } else if (type == EV_SCREEN) {
        if (a != 1) save();
        charm_clock_dim(&face, a == 2);
        confirm = NONE;
        draw();
    } else if (load_op) {
        return;
    } else if (button == BUTTON_PRIMARY) {
        action(confirm == RESET ? skip.button : confirm ? reset.button : primary.button);   /* its check mark, while it asks */
    } else if (tapped) {
        action(tapped);
    }
}
