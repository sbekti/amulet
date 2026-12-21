/* Focus for 25 minutes, then take a break. Each phase starts on request. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.7\",\"name\":\"pomodoro\",\"title\":\"Pomodoro\",\"icon\":\"timer\",\"color\":\"red\","
                "\"description\":\"Focus for 25 minutes, then take a break.\",\"uses\":[\"speaker\"]}");

enum { FOCUS, SHORT_BREAK, LONG_BREAK };
enum { TICK = 1 };
enum { NONE, RESET, SKIP };
enum { RING = 360 };   /* a degree a step */

static const int minutes[] = {25, 5, 15};
static const char *const names[] = {"Focus", "Short Break", "Long Break"};

typedef struct {
    int32_t version, phase, completed, left_ms;
} session_t;

static session_t session = {1, FOCUS, 0, 25 * 60000}, saved;
static int running, dim, test_mode, confirm, load_op, dirty;
static uint32_t last_ms, chime_ms;
static int reminder;
static int phase_label, time_label, count_label, ring, marks[4];
static charm_action_t primary, reset, skip;
static int32_t speaker = -1, tone = -1;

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
    if (tone < 0) return;
    static const float DOWN[][2] = { { 1047, 160 }, { 784, 160 }, { 523, 600 } };
    static const float UP[][2] = { { 523, 140 }, { 784, 140 }, { 1047, 220 }, { 1047, 600 } };
    const float (*notes)[2] = up ? UP : DOWN;
    for (int i = 0; i < (up ? 4 : 3); i++) {
        float p[3] = { notes[i][0], notes[i][1], 80 };
        dev_call(speaker, tone, p, sizeof p, "");
    }
    sys_log(up ? "chime up" : "chime down");
}

static void two_digits(char *s, int v) { s[0] = (char)('0' + v / 10 % 10); s[1] = (char)('0' + v % 10); }

static void countdown(int force)
{
    static int shown_time, shown_left;
    int unit = dim ? 60000 : 1000;
    int time = (session.left_ms + unit - 1) / unit;
    if (force || time != shown_time) {
        char text[6] = "00:00";
        if (dim) {
            two_digits(text, time);
            text[2] = 0;
        } else {
            two_digits(text, time / 60);
            two_digits(text + 3, time % 60);
        }
        ui_set_text(time_label, P_TEXT, text);
        shown_time = time;
    }
    if (dim) return;
    int total = duration(session.phase);
    int left = (session.left_ms * RING + total - 1) / total;
    if (force || left != shown_left) {
        ui_set(ring, P_VALUE, left);
        shown_left = left;
    }
}

static void draw(void)
{
    static const int colors[] = {0xff9385, 0x79dfbf, 0x91caff};
    int color = colors[session.phase];
    const char *title = names[session.phase];
    if (confirm == RESET) title = "Reset Timer?";
    if (confirm == SKIP) title = session.phase == FOCUS ? "Go to Break?" : "Go to Focus?";
    ui_set_text(phase_label, P_TEXT, title);
    ui_set(phase_label, P_TEXT_COLOR, color);
    ui_set(time_label, P_TEXT_COLOR, dim ? 0x6e6a80 : MUSE_CHARM_ON_SURFACE);
    ui_set(count_label, P_HIDDEN, !dim);
    ui_set(phase_label, P_HIDDEN, dim);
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
    countdown(1);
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
    running = on;
    dirty = 1;
    confirm = NONE;
    last_ms = sys_millis();
    sys_ambient(on);
    if (!on) save();
    draw();
}

static void tick(void)
{
    uint32_t now = sys_millis();
    if (running) {
        uint32_t elapsed = now - last_ms;
        last_ms = now;
        if (elapsed >= (uint32_t)session.left_ms) {
            advance(1);
            set_running(0);
            chime(session.phase == FOCUS);
            reminder = 1;
            chime_ms = now;
            sys_log(names[session.phase]);
        } else {
            session.left_ms -= elapsed;
            countdown(0);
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
    ring = charm_ring(RING);
    phase_label = charm_label(UI_ROOT, FONT_BODY, -66);
    count_label = charm_label(UI_ROOT, FONT_BODY, -6);
    ui_set_text(count_label, P_TEXT, "min");
    ui_set(count_label, P_TEXT_COLOR, 0x6e6a80);
    time_label = charm_label(UI_ROOT, FONT_DISPLAY, -36);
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
    speaker = dev_find(DEV_SPEAKER);
    if (speaker >= 0) tone = dev_action(speaker, "tone");
    load_op = state_local_load(&saved, sizeof(saved));
    sys_timer(TICK, 250, 1);
    draw();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (running) {
        uint32_t elapsed = (uint32_t)sys_millis() - last_ms;
        if (elapsed < (uint32_t)session.left_ms) session.left_ms -= elapsed;
        else advance(1);
        save();
    }
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    static int pressed;
    if (type == EV_DONE && a == load_op) {
        if (!dirty && !test_mode && b == sizeof(saved) && valid(&saved)) {
            session = saved;
            draw();
            sys_log("restored");
        }
    } else if (type == EV_TIMER && a == TICK) {
        tick();
    } else if (type == EV_SCREEN) {
        dim = a == 2;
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
    } else if (type == EV_BUTTON && (a == BUTTON_PRIMARY || a == BUTTON_SECONDARY)) {
        if (b == BTN_UP && pressed == a) {
            if (a == BUTTON_PRIMARY && !confirm) action(primary.button);
            else back();
        }
        pressed = b == BTN_DOWN ? a : 0;
    }
}
