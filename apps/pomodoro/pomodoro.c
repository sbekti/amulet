/*
 * Pomodoro: 25 min focus, 5 min break, a 15 min break after every fourth focus.
 *
 * KEY3 (or a tap): start, pause, resume, or start the phase that's ready.
 * KEY3 held: back to the start of this phase. BOOT: skip to the next phase.
 * Running, it stays on screen dim (sys_ambient) with the minutes left; paused
 * or waiting, the screen sleeps as usual. A phase ends with a mallet chime,
 * played again a minute later if nothing was pressed.
 *
 * The type and colours are the home screen's (FONT_DISPLAY, FONT_BODY).
 */
#include "../../esp32/components/muse_apps/sdk/gadget.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"pomodoro\",\"title\":\"Pomodoro\",\"icon\":\"timer\",\"color\":\"red\","
                "\"uses\":[\"speaker\"]}");

enum { FOCUS, SHORT_BREAK, LONG_BREAK };
static const char *const PHASE_NAME[] = { "Focus", "Short break", "Long break" };
static const int32_t PHASE_S[] = { 25 * 60, 5 * 60, 15 * 60 };

/* The home screen's palette (muse_home.c), a tomato red for focus. */
#define TEXT 0xF2EFFF
#define DIM 0x8B84A8
#define TRACK 0x1A1530
#define FOCUS_RED 0xE5432F
#define BREAK_MINT 0x6FF0BF
#define AMBIENT_GREY 0x6E6A80
#define TICK_TIMER 1

static int phase = FOCUS;
static int done_in_set;        /* focus sessions finished, 0..4 */
static int running;
static int32_t left_ms;        /* time left in this phase */
static int32_t last_ms;        /* when left_ms was last brought up to date */
static int test_mode;          /* the bench's EV_BUTTON UP: phases last seconds, not minutes */
static int dim;
static int32_t rechime_at;     /* 0: no second chime due */
static int chime_up;           /* the chime due: 1 rising (break over), 0 falling */

static int32_t ring, phase_label, time_label, state_label, dots[4];
static int32_t speaker = -1, tone = -1;

static int32_t phase_ms(void) { return PHASE_S[phase] * (test_mode ? 1000 / 60 : 1000); }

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

static void draw_countdown(int force)
{
    static int32_t shown_progress, shown_time;
    int32_t total = phase_ms();
    int32_t progress = (int32_t)((int64_t)(total - left_ms) * 1000 / total);
    if (force || progress != shown_progress) {
        ui_set(ring, P_VALUE, progress);
        shown_progress = progress;
    }

    int32_t unit = dim ? 60000 : 1000;
    int32_t time = (left_ms + unit - 1) / unit;
    if (!force && time == shown_time) return;
    shown_time = time;
    char text[8];
    if (dim) {
        int k = 0;
        if (time >= 10) text[k++] = (char)('0' + time / 10);
        text[k++] = (char)('0' + time % 10);
        text[k] = 0;
    } else {
        two_digits(text, time / 60);
        text[2] = ':';
        two_digits(text + 3, time % 60);
        text[5] = 0;
    }
    ui_set_text(time_label, P_TEXT, text);
}

static void draw(void)
{
    draw_countdown(1);
    uint32_t accent = phase == FOCUS ? FOCUS_RED : BREAK_MINT;
    ui_style(ring, PART_INDICATOR, P_ARC_COLOR, (int32_t)(dim ? AMBIENT_GREY : accent));
    ui_style(ring, PART_INDICATOR, P_ARC_WIDTH, dim ? 3 : 18);
    ui_style(ring, PART_MAIN, P_ARC_OPA, dim ? OPA_TRANSP : OPA_COVER);

    ui_set(time_label, P_TEXT_COLOR, dim ? AMBIENT_GREY : TEXT);

    ui_set_text(phase_label, P_TEXT, dim ? "min" : PHASE_NAME[phase]);
    ui_set(phase_label, P_TEXT_COLOR, (int32_t)(dim ? AMBIENT_GREY : accent));
    const char *state = "";
    if (!running) {
        state = left_ms != phase_ms() ? "Paused" : phase != FOCUS ? "Break ready" : done_in_set ? "Focus ready" : "Press to start";
    }
    ui_set_text(state_label, P_TEXT, state);
    ui_set(state_label, P_HIDDEN, dim);
    for (int i = 0; i < 4; i++) {
        int on = i < done_in_set;
        ui_set(dots[i], P_BG_OPA, on && !dim ? OPA_COVER : OPA_TRANSP);
        ui_set(dots[i], P_BORDER_COLOR, (int32_t)(on ? (dim ? AMBIENT_GREY : FOCUS_RED) : (dim ? 0x3A3748 : DIM)));
    }
}

static void set_running(int on)
{
    running = on;
    last_ms = sys_millis();
    sys_ambient(on);   /* dim while it runs; sleep as usual while it waits */
    draw();
}

static void enter_phase(int next)
{
    phase = next;
    left_ms = phase_ms();
    set_running(0);
    sys_log(PHASE_NAME[phase]);
}

static void next_phase(void)
{
    if (phase == FOCUS) {
        done_in_set++;
        enter_phase(done_in_set >= 4 ? LONG_BREAK : SHORT_BREAK);
    } else {
        if (phase == LONG_BREAK) done_in_set = 0;
        enter_phase(FOCUS);
    }
}

static void tick(void)
{
    int32_t now = sys_millis();
    if (running) {
        left_ms -= now - last_ms;
        last_ms = now;
        if (left_ms <= 0) {
            chime_up = phase != FOCUS;
            chime(chime_up);
            rechime_at = (now + (test_mode ? 1000 : 60000)) | 1;   /* never 0: 0 means none due */
            next_phase();   /* stops it: sys_ambient(0) lights the dim screen for the news */
            return;
        }
    }
    if (rechime_at && now - rechime_at >= 0) {
        rechime_at = 0;
        chime(chime_up);
    }
    if (running) draw_countdown(0);
}

static void primary(void)
{
    rechime_at = 0;
    set_running(!running);
    sys_log(running ? "start" : "pause");
}

static int32_t label(int32_t font, int32_t dy)
{
    int32_t l = ui_create(W_LABEL, UI_ROOT);
    ui_set(l, P_TEXT_FONT, font);
    ui_align(l, ALIGN_CENTER, 0, dy);
    return l;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, 0x000000);
    ui_set(UI_ROOT, P_CLICKABLE, 1);
    ui_on(UI_ROOT, UI_CLICKED);   /* a tap, not a swipe; and a control, for Settings > Sound > Tap sound */
    int32_t side = sys_info(INFO_SCREEN_WIDTH) < sys_info(INFO_SCREEN_HEIGHT) ? sys_info(INFO_SCREEN_WIDTH) : sys_info(INFO_SCREEN_HEIGHT);

    ring = ui_create(W_ARC, UI_ROOT);
    ui_set(ring, P_WIDTH, side * 3 / 4);
    ui_set(ring, P_HEIGHT, side * 3 / 4);
    ui_align(ring, ALIGN_CENTER, 0, 0);
    ui_set(ring, P_ROTATION, 270);
    ui_set(ring, P_BG_START_ANGLE, 0);
    ui_set(ring, P_BG_END_ANGLE, 360);
    ui_set(ring, P_MAX_VALUE, 1000);
    ui_set(ring, P_CLICKABLE, 0);
    ui_style(ring, PART_MAIN, P_ARC_WIDTH, 18);
    ui_style(ring, PART_MAIN, P_ARC_COLOR, TRACK);
    ui_style(ring, PART_INDICATOR, P_ARC_ROUNDED, 1);
    ui_style(ring, PART_KNOB, P_BG_OPA, OPA_TRANSP);
    ui_style(ring, PART_KNOB, P_PAD_ALL, 0);

    time_label = label(FONT_DISPLAY, 0);
    phase_label = label(FONT_BODY, -side / 8);
    state_label = label(FONT_BODY, side / 8);
    ui_set(state_label, P_TEXT_COLOR, DIM);
    for (int i = 0; i < 4; i++) {
        dots[i] = ui_create(W_OBJ, UI_ROOT);
        ui_set(dots[i], P_WIDTH, 14);
        ui_set(dots[i], P_HEIGHT, 14);
        ui_set(dots[i], P_RADIUS, RADIUS_CIRCLE);
        ui_set(dots[i], P_BORDER_WIDTH, 2);
        ui_set(dots[i], P_BG_COLOR, FOCUS_RED);
        ui_set(dots[i], P_CLICKABLE, 0);
        ui_align(dots[i], ALIGN_CENTER, (i - 2) * 26 + 13, side / 4 - 10);
    }

    speaker = dev_find(DEV_SPEAKER);
    if (speaker >= 0) tone = dev_action(speaker, "tone");
    sys_timer(TICK_TIMER, 250, 1);
    enter_phase(FOCUS);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == TICK_TIMER) {
        tick();
    } else if (type == EV_SCREEN) {
        dim = a == 2;
        draw();
    } else if (type == EV_UI && a == UI_ROOT && b == UI_CLICKED) {
        primary();
    } else if (type == EV_BUTTON && a == BUTTON_PRIMARY && b == BTN_DOWN) {
        primary();
    } else if (type == EV_BUTTON && a == BUTTON_PRIMARY && b == BTN_LONG) {
        rechime_at = 0;
        left_ms = phase_ms();
        set_running(0);
        sys_log("reset");
    } else if (type == EV_BUTTON && a == BUTTON_SECONDARY && b == BTN_DOWN) {
        rechime_at = 0;
        next_phase();
        sys_log("skip");
    } else if (type == EV_BUTTON && a == BUTTON_UP && b == BTN_DOWN) {
        test_mode = 1;   /* bench only: this board has no UP key */
        enter_phase(phase);
    }
}
