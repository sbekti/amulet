/* Focus for 25 minutes, then take a break. Each phase starts on request, and goes on after the app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"pomodoro\",\"title\":\"Pomodoro\",\"icon\":\"tomato\",\"color\":\"red\","
                "\"description\":\"Focus for 25 minutes, then take a break.\",\"uses\":[\"speaker\"]}");

enum { FOCUS, SHORT_BREAK, LONG_BREAK };
enum { TICK = 1 };
enum { NONE, RESET, SKIP };

static const int minutes[] = {25, 5, 15};
static const char *const names[] = {"Focus", "Short Break", "Long Break"};
static const char *const done[] = {"Focus done", "Break done", "Break done"};

typedef struct {
    int32_t version, phase, completed, left_ms;
} session_t;

static session_t session = {1, FOCUS, 0, 25 * 60000}, saved;
static int running, test_mode, confirm, load_op, dirty;   /* running: the charm keeps the time (sys_keep) */
static uint32_t chime_ms;
static int reminder;
static int ring, marks[4];
static charm_clock_t face;
static charm_action_t primary, reset, skip;

static int duration(int phase)
{
    return minutes[phase] * (test_mode ? 1000 : 60000);
}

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
    sys_log(up ? "chime up" : "chime down");
}

static void countdown(void)
{
    charm_clock_show(&face, session.left_ms, 1);
    charm_ring_left(ring, session.left_ms, duration(session.phase));
}

static void draw(void)
{
    static const int colors[] = {0xff9385, 0x79dfbf, 0x91caff};
    int color = colors[session.phase];
    const char *title = names[session.phase];
    if (confirm == RESET) title = "Reset Timer?";
    if (confirm == SKIP) title = session.phase == FOCUS ? "Go to Break?" : "Go to Focus?";
    int dim = face.dim;
    ui_set_text(face.title, P_TEXT, title);
    ui_set(face.title, P_TEXT_COLOR, color);
    ui_set(ring, P_HIDDEN, dim);
    ui_style(ring, PART_INDICATOR, P_ARC_COLOR, color);
    for (int i = 0; i < 4; i++) {
        ui_set(marks[i], P_HIDDEN, dim);
        ui_set(marks[i], P_BG_COLOR, i < session.completed ? colors[FOCUS] : MUSE_CHARM_SURFACE_HIGH);
    }
    ui_set(primary.button, P_HIDDEN, dim || confirm);
    ui_set(primary.button, P_BG_COLOR, color);
    ui_set_text(primary.label, P_TEXT, running ? CHARM_ICON_PAUSE : CHARM_ICON_PLAY);
    ui_set(reset.button, P_HIDDEN, dim);
    ui_set(skip.button, P_HIDDEN, dim);
    /* The question takes the buttons' places: cancel where reset is, the answer where skip is. */
    ui_set_text(reset.label, P_TEXT, confirm ? CHARM_ICON_CLOSE : CHARM_ICON_RESET);
    ui_set_text(skip.label, P_TEXT, confirm ? CHARM_ICON_CHECK : CHARM_ICON_SKIP);
    ui_set(skip.button, P_BG_COLOR, confirm ? color : MUSE_CHARM_SURFACE);
    ui_set(skip.label, P_TEXT_COLOR, confirm ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE);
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

static void save(void)
{
    if (!test_mode && dirty && state_local_save(&session, sizeof(session)) < 0) sys_log("save unavailable");
}

static void set_running(int on)
{
    if (sys_keep(on ? KEEP_COUNTDOWN : KEEP_NONE, session.left_ms, done[session.phase]) < 0) on = 0;
    running = on;
    dirty = 1;
    confirm = NONE;
    sys_ambient(on);
    if (!on) save();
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
            sys_log(names[session.phase]);
        } else {
            countdown();
        }
    }
    if (reminder && now - chime_ms >= (test_mode ? 1000u : 60000u)) {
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
        sys_log(running ? "start" : "pause");
        return;
    }
    if (!confirm) {
        confirm = button == reset.button ? RESET : SKIP;
        draw();
        return;
    }
    if (button == reset.button) {
        back();
        return;
    }
    int choice = confirm;
    if (choice == RESET) session.left_ms = duration(session.phase);
    else advance(0);
    set_running(0);
    sys_log(choice == RESET ? "reset" : "skip");
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    ring = charm_ring(360);
    face = charm_clock(-36);
    for (int i = 0; i < 4; i++) {
        marks[i] = ui_create(W_OBJ, UI_ROOT);
        ui_set(marks[i], P_WIDTH, charm_px(7));
        ui_set(marks[i], P_HEIGHT, charm_px(7));
        ui_set(marks[i], P_RADIUS, RADIUS_CIRCLE);
        ui_set(marks[i], P_BG_OPA, 255);
        ui_set(marks[i], P_BORDER_WIDTH, 0);
        ui_align(marks[i], ALIGN_CENTER, charm_px(14 * i - 21), charm_px(-8));
    }
    primary = charm_icon_action(0, 44, 60, 1);
    reset = charm_icon_action(-62, 44, 48, 0);
    skip = charm_icon_action(62, 44, 48, 0);
    load_op = state_local_load(&saved, sizeof(saved));
    sys_timer(TICK, 250, 1);
    draw();
}

/* Goes on from what was saved, and from the time the charm kept while the app was closed. */
static void restore(int size)
{
    if (dirty || test_mode) return;
    if (size == sizeof(saved) && valid(&saved)) session = saved;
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
    sys_log("restored");
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b);
    if (button == BUTTON_PRIMARY) {
        action(confirm ? skip.button : primary.button);   /* its check mark, while it asks */
    } else if (button == BUTTON_SECONDARY) {
        back();
    } else if (type == EV_DONE && a == load_op) {
        restore(b);
    } else if (type == EV_TIMER && a == TICK) {
        tick();
    } else if (type == EV_SCREEN) {
        charm_clock_dim(&face, a == 2);
        confirm = NONE;
        draw();
    } else if (type == EV_UI && b == UI_CLICKED) {
        action(a);
    } else if (type == EV_GESTURE && a == GESTURE_RIGHT) {
        back();
    } else if (type == EV_BUTTON && a == BUTTON_UP && b == BTN_DOWN) {
        test_mode = 1;   /* the bench's accelerated cycle */
        session = (session_t){1, FOCUS, 0, duration(FOCUS)};
        set_running(0);
    }
}
