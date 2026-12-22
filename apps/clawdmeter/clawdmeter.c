/* How much of your Claude and Codex limits you have used. The numbers come from a service on your computer
 * (tools/amulet/usage/README.md), which the charm asks for this app. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.7\",\"name\":\"clawdmeter\",\"title\":\"Clawdmeter\",\"icon\":\"chart\",\"color\":\"orange\","
                "\"description\":\"See your Claude and Codex usage limits.\","
                "\"requires\":[\"usage\"],\"uses\":[\"battery\"]}");

#ifdef __wasm__
#define LVGL_IMPORT(name) __attribute__((import_module("lvgl"), import_name(#name)))
#else
#define LVGL_IMPORT(name)
#endif
LVGL_IMPORT(lv_image_set_scale) void image_set_scale(int32_t obj, int32_t scale);
LVGL_IMPORT(lv_image_set_antialias) void image_set_antialias(int32_t obj, int32_t on);

enum { CLAUDE, CODEX, ACCOUNTS };
enum { SESSION, WEEK, PERIODS };
enum { READ, SIGNED_OUT, UNREAD };
enum { TICK = 1 };
/* Why there are no numbers, or no new ones. */
enum { NOTHING, CONNECT, NO_WIFI, NO_ANSWER, WAITING, SIGN_IN };
enum { ASK_MS = 20000, ASK_DIM_MS = 60000, ASK_SOON_MS = 3000, OLD_S = 900 };
enum { GREEN = 0x97b975, AMBER = 0xffbb66, RED = 0xff8376, DIM = 0x6e6a80 };
enum { INSET = 10, STAGE_W = 55, STAGE_H = 52 };

/* The service's answer, number by number. */
typedef struct {
    int used, reset;   /* percent, or -1 without this limit; Unix seconds, or 0 before the period starts */
} period_t;
typedef struct {
    int state, observed, working;
    period_t periods[PERIODS];
} account_t;
typedef struct {
    int version, now, offset;
    account_t accounts[ACCOUNTS];
} usage_t;

static const char *const names[ACCOUNTS] = {"Claude", "Codex"};
static const int accents[ACCOUNTS] = {0xeb9266, 0x82c8e9};
static const struct {
    const char *title, *next;
} reasons[] = {
    [CONNECT] = {"Connect your computer", "Run amulet usage install there, then enter its address."},
    [NO_WIFI] = {"No Wi-Fi", "Turn it on in Settings."},
    [NO_ANSWER] = {"Can't reach your computer", "Is it on, and is the address right?"},
    [WAITING] = {"Getting your limits...", ""},
    [SIGN_IN] = {"Signed out", "Sign in again on your computer."},
};
static const int lengths[PERIODS] = {300 * 60, 10080 * 60};

static usage_t usage = {.accounts = {{.state = UNREAD}, {.state = UNREAD}}};
static char answer[1024];
static int problem;   /* why the last answer didn't come */
static int reading, next_ms, got_ms, failures;
static int shown, saved, loading, switched, dim, minute;
static int device, battery;

static int stage, clock_label, dots[ACCOUNTS];
static charm_action_t name;
static struct meter {
    int card, percent, period, note, pace, track, fill, mark;
} meters[PERIODS];
static int title, next;   /* a reason, in the meters' place */
static charm_action_t retry, change, enter;

/* ---- Text ---- */

static char *add(char *to, const char *text)
{
    while (*text) *to++ = *text++;
    *to = 0;
    return to;
}

static char *add_number(char *to, int n)
{
    char digits[11];
    int count = 0;
    do digits[count++] = (char)('0' + n % 10); while (n /= 10);
    while (count) *to++ = digits[--count];
    *to = 0;
    return to;
}

/* "5d 14h", "2h 15m", "2h" or "45m" */
static char *add_span(char *to, int seconds)
{
    int minutes = (seconds + 59) / 60, hours = minutes / 60;
    int big = hours >= 24 ? hours / 24 : hours, small = hours >= 24 ? hours % 24 : minutes % 60;
    if (big) to = add(add_number(to, big), hours >= 24 ? "d" : "h");
    if (big && small) to = add(to, " ");
    return small ? add(add_number(to, small), hours >= 24 ? "h" : "m") : to;
}

/* ---- The numbers ---- */

static int now(void)
{
    return usage.now + (int)((uint32_t)(sys_millis() - got_ms) / 1000);
}

static void ask(void)
{
    reading = file_read("/usage", 0, answer, sizeof(answer));
    if (reading < 0) reading = 0;
    next_ms = sys_millis() + ASK_SOON_MS;
}

static int parse(int size, usage_t *out)
{
    int *to = (int *)out, *end = (int *)(out + 1), at = 0;
    while (to < end) {
        while (at < size && answer[at] <= ' ') at++;
        int negative = at < size && answer[at] == '-', n = 0;
        int first = at += negative;
        for (; at < size && answer[at] >= '0' && answer[at] <= '9'; at++) n = n * 10 + answer[at] - '0';
        if (at == first) return 0;
        *to++ = negative ? -n : n;
    }
    return out->version == 1;
}

static void answered(int size)
{
    usage_t got;
    reading = 0;
    if (size > 0 && parse(size, &got)) {
        for (int i = 0; i < ACCOUNTS; i++) {   /* a service that just started: the last numbers stay */
            if (got.accounts[i].state == UNREAD) got.accounts[i] = usage.accounts[i];
        }
        usage = got;
        got_ms = sys_millis();
        problem = NOTHING;
        failures = 0;
    } else {
        failures++;
        problem = size == ERR_NOT_FOUND ? CONNECT : size == ERR_OFFLINE ? NO_WIFI : NO_ANSWER;
    }
    int waiting = problem || usage.accounts[CLAUDE].state == UNREAD || usage.accounts[CODEX].state == UNREAD;
    next_ms = sys_millis() + (waiting ? ASK_SOON_MS : dim ? ASK_DIM_MS : ASK_MS);
}

/* ---- The screen ---- */

static int part(int parent, int w, int h, int radius, int color)
{
    int o = ui_create(W_OBJ, parent);
    ui_set(o, P_WIDTH, charm_px(w));
    ui_set(o, P_HEIGHT, charm_px(h));
    ui_set(o, P_RADIUS, charm_px(radius));
    ui_set(o, P_BORDER_WIDTH, 0);
    ui_set(o, P_PAD_ALL, 0);
    ui_set(o, P_BG_OPA, 255);
    ui_set(o, P_BG_COLOR, color);
    ui_set(o, P_SCROLLABLE, 0);
    ui_set(o, P_CLICKABLE, 0);
    return o;
}

static int text(int card, int font, int align, int x, int y)
{
    int l = charm_label(card, font, 0);
    ui_align(l, align, charm_px(x), charm_px(y));
    return l;
}

/* Centered lines from y down. */
static int paragraph(int y)
{
    int l = charm_label(UI_ROOT, FONT_BODY, 0);
    ui_set(l, P_WIDTH, charm_px(212));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_align(l, ALIGN_TOP_MID, 0, charm_px(120 + y));
    return l;
}

static charm_action_t action(const char *label, int x, int primary)
{
    charm_action_t a = charm_action(x, 84, x ? 104 : 140, primary);
    ui_set_text(a.label, P_TEXT, label);
    return a;
}

static struct meter meter(const char *period)
{
    struct meter m;
    m.card = part(UI_ROOT, 224, 74, 16, MUSE_CHARM_SURFACE);
    m.percent = text(m.card, FONT_48, ALIGN_LEFT_MID, INSET, -19);
    m.period = text(m.card, FONT_BODY, ALIGN_RIGHT_MID, -INSET, -19);
    ui_set_text(m.period, P_TEXT, period);
    m.track = part(m.card, 224 - 2 * INSET, 7, 3, MUSE_CHARM_SURFACE_HIGH);
    ui_align(m.track, ALIGN_CENTER, 0, charm_px(4));
    m.fill = part(m.track, 7, 7, 3, GREEN);
    ui_align(m.fill, ALIGN_LEFT_MID, 0, 0);
    m.mark = part(m.card, 2, 13, 1, MUSE_CHARM_ON_SURFACE);
    m.note = text(m.card, FONT_BODY, ALIGN_LEFT_MID, INSET, 23);
    m.pace = text(m.card, FONT_BODY, ALIGN_RIGHT_MID, -INSET, 23);
    return m;
}

static void draw_meter(struct meter *m, period_t p, int length, const char *old)
{
    char line[48];
    int started = p.reset > now();
    int used = started || !p.reset ? p.used : 0;   /* past its reset: the next period */
    int left = started ? p.reset - now() : 0;
    int passed = started && left < length ? 100 - left / (length / 100) : 0;
    int fast = started && used > passed + 10;
    int color = used >= 100 ? RED : fast ? AMBER : GREEN;
    int gray = dim || old;

    add(add_number(line, used), "%");
    ui_set_text(m->percent, P_TEXT, line);
    if (started) add_span(add(line, "Resets in "), left);
    ui_set_text(m->note, P_TEXT, old && *old ? old : started ? line : "Not started yet");
    ui_set_text(m->pace, P_TEXT, gray ? "" : used >= 100 ? "Used up" : fast ? "Too fast" : "");
    ui_set(m->pace, P_TEXT_COLOR, color);
    ui_set(m->percent, P_TEXT_COLOR, gray ? DIM : MUSE_CHARM_ON_SURFACE);
    ui_set(m->period, P_TEXT_COLOR, gray ? DIM : MUSE_CHARM_ON_SURFACE);
    ui_set(m->note, P_TEXT_COLOR, dim ? DIM : MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(m->card, P_BG_OPA, dim ? 0 : 255);
    ui_set(m->track, P_HIDDEN, dim);
    ui_set(m->mark, P_HIDDEN, gray || !started);
    ui_set(m->fill, P_HIDDEN, !used);
    ui_set(m->fill, P_BG_COLOR, old ? DIM : color);
    int width = charm_px(224 - 2 * INSET);
    ui_set(m->fill, P_WIDTH, charm_px(7) + (width - charm_px(7)) * used / 100);
    ui_align(m->mark, ALIGN_LEFT_MID, charm_px(INSET - 1) + width * passed / 100, charm_px(4));
}

static int missing(const account_t *a)
{
    return a->state == READ ? NOTHING : problem ? problem : a->state == SIGNED_OUT ? SIGN_IN : WAITING;
}

static void draw(void)
{
    const account_t *a = &usage.accounts[shown];
    int reason = missing(a);
    char line[40];

    minute = now() / 60;
    int local = usage.now ? (now() + usage.offset) / 60 % 1440 : -1;
    char *end = line;
    if (local >= 0) {
        end = add(charm_two_digits(end, local / 60), ":");
        end = charm_two_digits(end, local % 60);
    }
    *end = 0;
    ui_set_text(clock_label, P_TEXT, line);
    ui_set(clock_label, P_TEXT_COLOR, dim ? DIM : MUSE_CHARM_ON_SURFACE);

    ui_set_text(name.label, P_TEXT, names[shown]);
    ui_set(name.label, P_TEXT_COLOR, dim ? DIM : accents[shown]);
    ui_set(stage, P_OPA, dim ? 100 : 255);
    for (int i = 0; i < ACCOUNTS; i++) {
        ui_set(dots[i], P_HIDDEN, dim);
        ui_set(dots[i], P_BG_COLOR, i == shown ? accents[shown] : MUSE_CHARM_OUTLINE);
    }

    const char *old = 0;
    if (failures > 1) {
        old = reasons[problem].title;
    } else if (now() - a->observed > OLD_S) {
        add(add_number(add(line, "Updated "), (now() - a->observed) / 60), " min ago");
        old = line;
    }
    int alone = a->periods[SESSION].used < 0 || a->periods[WEEK].used < 0;
    for (int i = 0; i < PERIODS; i++) {
        int here = !reason && a->periods[i].used >= 0;
        ui_set(meters[i].card, P_HIDDEN, !here);
        if (!here) continue;
        ui_align(meters[i].card, ALIGN_CENTER, 0, charm_px(alone ? 38 : i == SESSION ? 0 : 78));
        draw_meter(&meters[i], a->periods[i], lengths[i], old && i == WEEK && !alone ? "" : old);
    }

    int buttons = !dim && (reason == CONNECT || reason == NO_ANSWER);
    ui_set(title, P_HIDDEN, !reason);
    ui_set(next, P_HIDDEN, !reason);
    if (reason) {
        ui_set_text(title, P_TEXT, reasons[reason].title);
        ui_set_text(next, P_TEXT, reasons[reason].next);
        ui_set(title, P_TEXT_COLOR, dim ? DIM : MUSE_CHARM_ON_SURFACE);
        ui_set(next, P_TEXT_COLOR, dim ? DIM : MUSE_CHARM_ON_SURFACE_VARIANT);
    }
    ui_set(retry.button, P_HIDDEN, !buttons || reason == CONNECT);
    ui_set(change.button, P_HIDDEN, !buttons || reason == CONNECT);
    ui_set(enter.button, P_HIDDEN, !buttons || reason != CONNECT);
}

static void draw_mascot(void)
{
    static const signed char parts[][4] = {
        {18, 10, 19, 13}, {14, 15, 27, 5}, {20, 7, 4, 3}, {31, 7, 4, 3}, {20, 23, 3, 4}, {25, 23, 3, 4}, {30, 23, 3, 4}, {34, 23, 3, 4},
    };
    cv_fill(stage, 0);
    for (unsigned i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        cv_rect(stage, parts[i][0], parts[i][1], parts[i][2], parts[i][3], 0, accents[shown]);
    }
    cv_rect(stage, 22, 13, 2, 3, 0, 0);
    cv_rect(stage, 31, 13, 2, 3, 0, 0);
}

/* ---- What happens ---- */

static void switch_account(void)
{
    shown = !shown;
    switched = 1;
    state_local_save(&shown, sizeof(shown));
    draw_mascot();
    draw();
}

static void tick(void)
{
    gadget_reading_t power;
    sys_ambient(battery > 0 && dev_read(battery, &power, sizeof(power)) > DEV_BATTERY_USB && power.v[DEV_BATTERY_USB] > 0);
    if (!reading && (int)((uint32_t)sys_millis() - (uint32_t)next_ms) >= 0) ask();
    if (usage.now && now() / 60 != minute) draw();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    device = dev_find("usage");
    battery = dev_find(DEV_BATTERY);

    stage = ui_create(W_CANVAS, UI_ROOT);
    ui_set(stage, P_WIDTH, STAGE_W);
    ui_set(stage, P_HEIGHT, STAGE_H);
    image_set_antialias(stage, 0);
    image_set_scale(stage, 4 * 256);
    ui_align(stage, ALIGN_CENTER, charm_px(-57), charm_px(-70));

    clock_label = charm_label(UI_ROOT, FONT_48, 0);
    ui_align(clock_label, ALIGN_CENTER, charm_px(60), charm_px(-98));
    name = charm_action(60, -63, 100, 0);
    ui_set(name.button, P_BG_OPA, 0);
    ui_style(name.button, STATE_PRESSED, P_BG_OPA, 255);
    ui_align(name.label, ALIGN_CENTER, 0, charm_px(-5));
    for (int i = 0; i < ACCOUNTS; i++) {
        dots[i] = part(name.button, 5, 5, 2, 0);
        ui_align(dots[i], ALIGN_CENTER, charm_px(i ? 5 : -5), charm_px(14));
    }
    meters[SESSION] = meter("5-hour");
    meters[WEEK] = meter("Weekly");

    title = paragraph(-10);
    next = paragraph(8);
    retry = action("Try Again", -56, 1);
    change = action("Address", 56, 0);
    enter = action("Enter Address", 0, 1);

    loading = state_local_load(&saved, sizeof(saved));
    ask();
    sys_timer(TICK, 1000, 1);
    draw_mascot();
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b);
    int tapped = type == EV_UI && b == UI_CLICKED ? a : 0;
    if (button == BUTTON_SECONDARY || (type == EV_GESTURE && a == GESTURE_RIGHT)) {
        sys_exit();
    } else if (button == BUTTON_PRIMARY || (tapped && tapped == name.button) ||
               (type == EV_GESTURE && (a == GESTURE_UP || a == GESTURE_DOWN))) {
        switch_account();
    } else if (tapped && (tapped == change.button || tapped == enter.button)) {
        dev_call(device, 0, 0, 0, "");
    } else if (tapped && tapped == retry.button) {
        problem = NOTHING;
        failures = 0;
        if (!reading) ask();
        draw();
    } else if (type == EV_TIMER) {
        tick();
    } else if (type == EV_DONE && a == reading) {
        answered(b);
        draw();
    } else if (type == EV_DONE && a == loading && b == sizeof(saved) && saved == CODEX && !switched) {
        shown = saved;
        draw_mascot();
        draw();
    } else if (type == EV_SCREEN) {
        dim = a == 2;
        if (a == 1) next_ms = sys_millis();
        draw();
    }
}
