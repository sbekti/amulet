/* How much of your Claude and Codex limits you have used. The numbers come from a service on your computer
 * (tools/amulet/usage/README.md), which the charm asks for this app. */
#ifdef __wasm__   /* small before fast: the charm keeps an app's code and data in memory, besides its file */
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#endif
#include "../../esp32/components/muse_apps/sdk/charm.h"

#ifndef APP_ID
#define APP_ID "clawdmeter"
#endif
#define MANIFEST(json) GADGET_MANIFEST(json)   /* with APP_ID in place */
MANIFEST("{\"api\":\"1.9\",\"name\":\"" APP_ID "\",\"title\":\"Clawdmeter\",\"icon\":\"usage\",\"color\":\"orange\","
         "\"description\":\"See your Claude and Codex usage limits.\","
         "\"requires\":[\"usage\"],\"uses\":[\"battery\",\"speaker\"]}");

enum { CLAUDE, CODEX, ACCOUNTS, COMPUTER = ACCOUNTS, PAGES };
enum { SESSION, WEEK, PERIODS };
enum { READ, SIGNED_OUT, UNREAD };
enum { QUIET, WORKS, WAITS };
enum { TICK = 1 };
/* Why there are no numbers, or no new ones. */
enum { NOTHING, CONNECT, NO_WIFI, NO_ANSWER, STARTING, SIGN_IN, CONNECTED };
enum { ASK_MS = 5000, OLD_S = 900 };
enum { GREEN = 0x97b975, AMBER = 0xffbb66, RED = 0xff8376 };
enum { INSET = 10 };

/* The service's answer, number by number. */
typedef struct {
    int used, reset;   /* percent, or -1 without this limit; Unix seconds, or 0 before the period starts */
} period_t;
typedef struct {
    int state, observed, sessions;
    period_t periods[PERIODS];
} account_t;
typedef struct {
    int version, now, offset;
    account_t accounts[ACCOUNTS];
} usage_t;

static const char *const names[PAGES] = {"Claude", "Codex", "Computer"};
static const int accents[PAGES] = {0xeb9266, 0x82c8e9, MUSE_CHARM_ON_SURFACE};
static const struct {
    const char *title, *next;
} reasons[] = {
    [CONNECT] = {"Connect your computer", "Run amulet usage install there, then enter its address."},
    [NO_WIFI] = {"No Wi-Fi", "Turn it on in Settings."},
    [NO_ANSWER] = {"Can't reach your computer", "Is it on? Is the address right?"},
    [STARTING] = {"Getting your limits...", ""},
    [SIGN_IN] = {"Signed out", "Sign in again on your computer."},
    [CONNECTED] = {"Connected", "Your limits come from there."},
};
static const int lengths[PERIODS] = {300 * 60, 10080 * 60};

#include "character.h"

static usage_t usage = {.accounts = {{.state = UNREAD}, {.state = UNREAD}}};
static char answer[1024];
static int problem;   /* why the last answer didn't come */
static int reading, next_ms, got_ms, failures;
static int shown, chosen, picked, saved = -1, loaded, loading, save_op, switched, dark, dim, minute;
static int device, battery;

static int greet, clock_label, alert, alert_label, dots[PAGES];
static charm_action_t name;
static struct meter {
    int card, percent, period, note, pace, track, fill, mark;
} meters[PERIODS];
static int title, next;   /* a reason, in the meters' place, or the computer's page */
static charm_action_t retry, change, enter;

/* ---- Text ---- */

/* "5d 14h", "2h 15m", "2h" or "45m" */
static char *add_span(char *to, int seconds)
{
    int minutes = (seconds + 59) / 60, hours = minutes / 60;
    int big = hours >= 24 ? hours / 24 : hours, small = hours >= 24 ? hours % 24 : minutes % 60;
    if (big) to = charm_add_text(charm_add_number(to, big), hours >= 24 ? "d" : "h");
    if (big && small) to = charm_add_text(to, " ");
    return small ? charm_add_text(charm_add_number(to, small), hours >= 24 ? "h" : "m") : to;
}

/* ---- The numbers ---- */

static int now(void)
{
    return usage.now + (int)((uint32_t)(sys_millis() - got_ms) / 1000);
}

static int left_of(period_t p) { return p.reset > now() ? p.reset - now() : 0; }

/* Past its reset, a period is as good as new. */
static int used_of(period_t p) { return left_of(p) || !p.reset ? p.used : 0; }

/* How much of the period has passed, in percent. */
static int passed_of(period_t p, int length)
{
    int left = left_of(p);
    return left && left < length ? 100 - left / (length / 100) : 0;
}

static int too_fast(period_t p, int length) { return left_of(p) && used_of(p) > passed_of(p, length) + 10; }

/* One lost answer is nothing to show. */
static int lost(void) { return failures > 1; }

/* The computer's page comes after Codex, whose character stays. */
static int account(void) { return shown == CLAUDE ? CLAUDE : CODEX; }

static void ask(void)
{
    reading = file_read("/usage", 0, answer, sizeof(answer));
    if (reading < 0) reading = 0;
    next_ms = sys_millis() + ASK_MS;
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
    next_ms = sys_millis() + ASK_MS;
}

/* ---- The screen ---- */

static int text(int card, int font, int align, int x, int y)
{
    int l = charm_label(card, font, 0);
    ui_align(l, align, charm_px(x), charm_px(y));
    return l;
}

/* Centered lines from y down. */
static int paragraph(int y)
{
    int l = charm_lines(0, 224, MUSE_CHARM_ON_SURFACE);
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
    m.card = charm_shape(UI_ROOT, 224, 74, 16, MUSE_CHARM_SURFACE);
    m.percent = text(m.card, FONT_HEADLINE, ALIGN_LEFT_MID, INSET, -19);
    m.period = text(m.card, FONT_BODY, ALIGN_RIGHT_MID, -INSET, -19);
    ui_set_text(m.period, P_TEXT, period);
    m.track = charm_shape(m.card, 224 - 2 * INSET, 7, 3, MUSE_CHARM_SURFACE_HIGH);
    ui_align(m.track, ALIGN_CENTER, 0, charm_px(4));
    m.fill = charm_shape(m.track, 7, 7, 3, GREEN);
    ui_align(m.fill, ALIGN_LEFT_MID, 0, 0);
    m.mark = charm_shape(m.card, 2, 13, 1, MUSE_CHARM_ON_SURFACE);
    m.note = text(m.card, FONT_BODY, ALIGN_LEFT_MID, INSET, 23);
    m.pace = text(m.card, FONT_BODY, ALIGN_RIGHT_MID, -INSET, 23);
    return m;
}

static void draw_meter(struct meter *m, period_t p, int length, const char *old)
{
    char line[48];
    int left = left_of(p), used = used_of(p), passed = passed_of(p, length), fast = too_fast(p, length);
    int color = used >= 100 ? RED : fast ? AMBER : GREEN;
    int gray = dim || old;

    charm_add_text(charm_add_number(line, used), "%");
    ui_set_text(m->percent, P_TEXT, line);
    if (left) add_span(charm_add_text(line, "Resets in "), left);
    ui_set_text(m->note, P_TEXT, old && *old ? old : left ? line : "Not started yet");
    ui_set_text(m->pace, P_TEXT, gray ? "" : used >= 100 ? "Used up" : fast ? "Too fast" : "");
    ui_set(m->pace, P_TEXT_COLOR, color);
    int text_color = dim ? MUSE_CHARM_DIM : old ? MUSE_CHARM_STALE : MUSE_CHARM_ON_SURFACE;
    ui_set(m->percent, P_TEXT_COLOR, text_color);
    ui_set(m->period, P_TEXT_COLOR, text_color);
    ui_set(m->note, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(m->card, P_BG_OPA, dim ? 0 : 255);
    ui_set(m->track, P_HIDDEN, dim);
    ui_set(m->mark, P_HIDDEN, gray || !left);
    ui_set(m->fill, P_HIDDEN, !used);
    ui_set(m->fill, P_BG_COLOR, old ? text_color : color);
    int width = charm_px(224 - 2 * INSET);
    ui_set(m->fill, P_WIDTH, charm_px(7) + (width - charm_px(7)) * used / 100);
    ui_align(m->mark, ALIGN_LEFT_MID, charm_px(INSET - 1) + width * passed / 100, charm_px(4));
}

static int missing(const account_t *a)
{
    if (shown == COMPUTER) return problem ? problem : usage.now ? CONNECTED : STARTING;
    return a->state == READ ? NOTHING : problem ? problem : a->state == SIGNED_OUT ? SIGN_IN : STARTING;
}

static void draw(void)
{
    const account_t *a = &usage.accounts[account()];
    int reason = missing(a);
    char line[40];

    minute = now() / 60;
    int local = usage.now ? (now() + usage.offset) / 60 % 1440 : -1;
    char *end = line;
    if (local >= 0) end = charm_time_of_day(end, local);
    *end = 0;
    ui_set_text(clock_label, P_TEXT, line);
    ui_set(clock_label, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE);
    int waits = a->sessions == WAITS && !lost();
    ui_set(clock_label, P_HIDDEN, waits);
    ui_set(alert, P_HIDDEN, !waits);
    ui_set(alert, P_BG_OPA, dim ? 0 : 255);
    ui_set(alert, P_BG_COLOR, accents[shown]);
    ui_set(alert_label, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_BACKGROUND);

    ui_set_text(name.label, P_TEXT, names[shown]);
    ui_set(name.label, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : accents[shown]);
    for (int i = 0; i < PAGES; i++) {
        ui_set(dots[i], P_HIDDEN, dim);
        ui_set(dots[i], P_BG_COLOR, i == shown ? accents[shown] : MUSE_CHARM_OUTLINE);
    }

    const char *old = 0;
    if (lost()) {
        old = reasons[problem].title;
    } else if (now() - a->observed > OLD_S) {
        charm_add_text(add_span(charm_add_text(line, "Updated "), now() - a->observed), " ago");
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

    int no_answer = !dim && reason == NO_ANSWER;
    ui_set(title, P_HIDDEN, !reason);
    ui_set(next, P_HIDDEN, !reason);
    if (reason) {
        ui_set_text(title, P_TEXT, reasons[reason].title);
        ui_set_text(next, P_TEXT, reasons[reason].next);
        ui_set(title, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE);
        ui_set(next, P_TEXT_COLOR, dim ? MUSE_CHARM_DIM : MUSE_CHARM_ON_SURFACE_VARIANT);
    }
    ui_set(retry.button, P_HIDDEN, !no_answer);
    ui_set(change.button, P_HIDDEN, !no_answer);
    ui_set(enter.button, P_HIDDEN, dim || no_answer || (reason != CONNECT && shown != COMPUTER));
    ui_set_text(enter.label, P_TEXT, reason == CONNECT ? "Enter Address" : "Change Address");
}

/* What the character makes of it. */
static int mood_of(const account_t *a)
{
    int fast = 0, used_up = 0;
    if (a->state != READ || lost()) return IDLE;
    for (int i = 0; i < PERIODS; i++) {
        fast |= too_fast(a->periods[i], lengths[i]);
        used_up |= used_of(a->periods[i]) >= 100;
    }
    return a->sessions == WAITS ? NEEDED : used_up ? USED_UP : a->sessions == QUIET ? IDLE : fast ? FAST : WORKING;
}

/* ---- What happens ---- */

static void show_page(int page)
{
    shown = page;
    switched = 1;
    character_show(account(), mood_of(&usage.accounts[account()]));
    draw();
}

/* A new answer came. A session that starts to wait for you comes on the screen, lights it, and chimes once. */
static void update(int size)
{
    static const charm_note_t CHIME[] = {{1319, 140}, {1319, 140}, {1760, 420}};
    const usage_t was = usage;
    answered(size);
    for (int k = 0; k < ACCOUNTS; k++) {
        int i = (account() + k) % ACCOUNTS;   /* the one on the screen first */
        if (usage.accounts[i].sessions != WAITS || was.accounts[i].sessions == WAITS) continue;
        if (was.now) {   /* not one from before the app opened */
            sys_ambient(0);   /* until the next tick() */
            charm_play(CHIME, 3);
        }
        if (i != shown) show_page(i);
        switched = 1;   /* it stays when the kept account is known */
        break;
    }
    const account_t *a = &usage.accounts[account()];
    period_t before = was.accounts[account()].periods[SESSION], after = a->periods[SESSION];
    character_mood(mood_of(a));
    if (a->state == READ && before.reset && after.reset != before.reset && after.used < before.used) {
        character_act(HAPPY);
    }
    draw();
}

static void tick(void)
{
    if (dark) return;
    gadget_reading_t power;
    /* No reading: no battery is fitted, so the charm runs on USB. */
    sys_ambient(dev_read(battery, &power, sizeof(power)) <= DEV_BATTERY_USB || power.v[DEV_BATTERY_USB] > 0);
    if (!reading && (int)((uint32_t)sys_millis() - (uint32_t)next_ms) >= 0) ask();
    if (usage.now && now() / 60 != minute) {
        draw();
        if (dim) character_walk();
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    device = dev_find("usage");
    battery = dev_find(DEV_BATTERY);

    stage_start();
    greet = charm_box(STAGE_Y, 110, 74);
    ui_align(greet, ALIGN_CENTER, charm_px(STAGE_X), charm_px(STAGE_Y));
    ui_on(greet, CHARM_TAP);
    clock_label = charm_label(UI_ROOT, FONT_HEADLINE, 0);
    ui_align(clock_label, ALIGN_CENTER, charm_px(60), charm_px(-98));
    alert = charm_shape(UI_ROOT, 96, 30, 15, 0);
    ui_align(alert, ALIGN_CENTER, charm_px(60), charm_px(-96));
    alert_label = charm_label(alert, FONT_BODY, 0);
    ui_set_text(alert_label, P_TEXT, "Needs you");
    name = charm_action(60, -63, 100, 0);
    ui_set(name.button, P_BG_OPA, 0);
    ui_style(name.button, STATE_PRESSED, P_BG_OPA, 255);
    ui_align(name.label, ALIGN_CENTER, 0, charm_px(-5));
    for (int i = 0; i < PAGES; i++) {
        dots[i] = charm_shape(name.button, 5, 5, 2, 0);
        ui_align(dots[i], ALIGN_CENTER, charm_px(10 * i - 5 * (PAGES - 1)), charm_px(14));
    }
    meters[SESSION] = meter("5-hour");
    meters[WEEK] = meter("Weekly");

    title = paragraph(-10);
    next = paragraph(12);
    retry = action("Try Again", -56, 1);
    change = action("Change", 56, 0);
    enter = action("", 0, 1);

    loading = state_local_load(&loaded, sizeof(loaded));
    ask();
    sys_timer(TICK, 1000, 1);
    character_show(shown, IDLE);
    draw();
}

/* chosen: the account the person picked last, which it opens with. Without a pick there is nothing to save. */
static void save(void)
{
    if (picked) charm_save(&save_op, &saved, &chosen, sizeof chosen);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    charm_saved(&save_op, type, a, b);
    int button = charm_button_up(type, a, b);
    int tapped = charm_tap(type, a, b);
    int swiped = type == EV_GESTURE ? a : 0;
    int back = charm_back(type, a, button), forth = swiped == GESTURE_LEFT;
    if (back && (shown == CLAUDE || (button && shown == CODEX))) {   /* from Codex a swipe right is a page back, to Claude */
        sys_exit();
    } else if (back || swiped || button == BUTTON_PRIMARY || (tapped && tapped == name.button)) {
        int page = back ? shown - 1 : forth ? shown + 1 : !shown;
        if (page == PAGES) return;
        if (page != COMPUTER) chosen = page, picked = 1;
        show_page(page);
    } else if (tapped && (tapped == change.button || tapped == enter.button)) {
        dev_call(device, 0, 0, 0, "");
        problem = STARTING;   /* the last answer says nothing about a new address */
        draw();
    } else if (tapped && tapped == retry.button) {
        problem = STARTING;
        if (!reading) ask();
        draw();
    } else if (tapped && tapped == greet) {
        character_act(HELLO);
    } else if (type == EV_TIMER) {
        if (a == FRAME) character_frame();
        else tick();
    } else if (type == EV_DONE && a == reading) {
        update(b);
    } else if (type == EV_DONE && a == loading) {
        int kept = b == sizeof(loaded) && loaded == CODEX ? CODEX : CLAUDE;
        if (!save_op) saved = kept;
        if (picked) return;
        chosen = kept;
        if (chosen != shown && !switched) show_page(chosen);
    } else if (type == EV_SCREEN) {
        if (a != 1) save();
        dark = a == 0;
        dim = a == 2;
        character_screen(a);
        if (a == 1) next_ms = sys_millis();
        draw();
    }
}

#ifdef __wasm__
#pragma clang attribute pop
#endif
