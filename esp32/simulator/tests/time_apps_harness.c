/* Pomodoro, Timer, Stopwatch, Alarm, Calculator and World Clock (apps/) on charm_app_sim.h. "flow" works each one with a finger, closing and opening it as
 * the charm does: every opening is a process of its own, so an app starts from nothing but what it saved and the time
 * the charm kept. Any other scene draws one screen for tools/amulet/test_ui.py. */
#undef NDEBUG
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "charm_app_sim.h"
#include "muse_tz.h"

#define APP(name) \
    void name##_start(void); \
    void name##_event(int32_t type, int32_t a, int32_t b);
APP(pomodoro) APP(timer) APP(stopwatch) APP(calculator) APP(worldclock) APP(alarm)
void pomodoro_stop(int32_t reason);
void timer_stop(int32_t reason);
void stopwatch_stop(int32_t reason);
void calculator_stop(int32_t reason);
void worldclock_stop(int32_t reason);
void stopwatch_frame(int32_t now);

typedef struct {
    const char *name;
    void (*start)(void);
    void (*event)(int32_t, int32_t, int32_t);
    void (*stop)(int32_t);
    void (*frame)(int32_t);
} app_t;
static const app_t POMODORO = { "pomodoro", pomodoro_start, pomodoro_event, pomodoro_stop, NULL };
static const app_t TIMER = { "timer", timer_start, timer_event, timer_stop, NULL };
static const app_t STOPWATCH = { "stopwatch", stopwatch_start, stopwatch_event, stopwatch_stop, stopwatch_frame };
static const app_t CALCULATOR = { "calculator", calculator_start, calculator_event, calculator_stop, NULL };
static const app_t WORLDCLOCK = { "worldclock", worldclock_start, worldclock_event, worldclock_stop, NULL };
static void nothing(int32_t reason) { (void)reason; }
static const app_t ALARM = { "alarm", alarm_start, alarm_event, nothing, NULL };
static const app_t *s_app;

/* What outlives an app: the charm's clock, its kept time and its flash. */
static struct {
    uint32_t now;
    int kind, notes;
    int64_t at;
    char text[32], state[256];
    int size, saves, alarm_count;
    int32_t alarms[8];
} *s_charm;
static bool s_ambient, s_awake;
static int s_fps;
static void *s_load_into;
static bool s_slow_load;   /* the flash is busy when the app opens */
static bool s_full;        /* the flash takes no saves */
static bool s_slow_save;   /* nor says so by itself: saved() does */

int32_t sys_keep(int32_t kind, int32_t ms, const char *text)
{
    assert(kind >= GADGET_KEEP_NONE && kind <= GADGET_KEEP_STOPWATCH && ms >= 0 && strlen(text) < sizeof(s_charm->text));
    s_charm->kind = kind;
    s_charm->at = kind == GADGET_KEEP_COUNTDOWN ? (int64_t)s_now + ms : (int64_t)s_now - ms;
    strcpy(s_charm->text, text);
    return 0;
}
int32_t sys_kept(void)
{
    if (s_charm->kind == GADGET_KEEP_NONE) return GADGET_ERR_NOT_FOUND;
    int64_t ms = s_charm->kind == GADGET_KEEP_COUNTDOWN ? s_charm->at - s_now : s_now - s_charm->at;
    return ms < 0 ? 0 : (int32_t)ms;
}
static bool s_no_room;
int32_t sys_alarms(const void *alarms, int32_t size)
{
    assert(size >= 0 && size <= (int32_t)sizeof(s_charm->alarms) && size % 4 == 0);
    if (s_no_room) return GADGET_ERR_LIMIT;
    memcpy(s_charm->alarms, alarms, (size_t)size);
    s_charm->alarm_count = size / 4;
    return 0;
}
int32_t sys_alarms_kept(void *alarms, int32_t size)
{
    assert(size == sizeof(s_charm->alarms));
    memcpy(alarms, s_charm->alarms, (size_t)size);
    return s_charm->alarm_count;
}
int32_t state_local_save(const void *data, int32_t size)
{
    assert(size > 0 && size <= 256);
    if (!s_full) {
        memcpy(s_charm->state, data, (size_t)size);
        s_charm->size = size;
    }
    int op = 8 + s_charm->saves++;
    if (!s_slow_save) muse_apps_post(GADGET_EV_DONE, op, s_full ? GADGET_ERR_FAILED : 0);
    return op;
}
int32_t state_local_load(void *buf, int32_t size)
{
    int n = s_charm->size < size ? s_charm->size : size;
    s_load_into = buf;
    if (!s_slow_load) muse_apps_post(GADGET_EV_DONE, 7, s_charm->size ? n : GADGET_ERR_NOT_FOUND);
    return 7;
}
/* The charm is in New York, and it's Thursday, December 24, 2026, 9:41 when it starts. */
static bool s_no_time, s_no_zone, s_phone_zone;   /* s_phone_zone: only the phone knows it, by its offset */
static int64_t s_start = 1798123260;
int64_t sys_time(void) { return s_no_time ? 0 : s_start * 1000 + s_now; }
int32_t sys_zone(int32_t zone, void *buf, int32_t size)
{
    if (zone < -1 || zone >= MUSE_TZ_COUNT) return GADGET_ERR_ARG;
    if (zone < 0 && s_phone_zone) return GADGET_ERR_NOT_FOUND;
    if (zone < 0) zone = muse_tz_find("America/New_York");
    return snprintf(buf, (size_t)size, "%s", MUSE_TZ[zone].name);
}
int32_t sys_zone_offset(int32_t zone, int32_t minute)
{
    if (zone < 0 && s_no_zone) return GADGET_ERR_NOT_FOUND;
    return muse_tz_offset(zone < 0 ? muse_tz_find("America/New_York") : zone, minute * 60LL);
}
int32_t ui_text_width(int32_t font, const char *text) { return gadget_ui_text_width(NULL, font, text); }
int32_t ui_plot_runs(int32_t o, int32_t columns, const void *runs, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_runs(NULL, o, columns, runs, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
}
int32_t ui_plot_light(int32_t o, int32_t x, const void *halves, int32_t len, int32_t color)
{
    assert(!gadget_ui_plot_light(NULL, o, x, halves, (uint32_t)len, color));
    return 0;
}
void sys_ambient(int32_t on) { s_ambient = on; }
void sys_keep_awake(int32_t on) { s_awake = on; }
int32_t sys_frame_rate(int32_t fps) { s_fps = fps; return 0; }
void sys_log(const char *text) { (void)text; }
int32_t dev_find(const char *name) { assert(!strcmp(name, "speaker")); return 1; }
int32_t dev_action(int32_t dev, const char *name) { assert(dev == 1 && !strcmp(name, "tone")); return 0; }
int32_t dev_call(int32_t dev, int32_t action, const void *params, int32_t len, const char *text)
{
    assert(dev == 1 && !action && params && len == 3 * sizeof(float) && !*text);
    s_charm->notes++;
    return 0;
}

static int s_clicked;   /* the last control */
static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_UI && b == GADGET_UI_CLICKED) s_clicked = a;
    if (type == GADGET_EV_DONE && b > 0) memcpy(s_load_into, s_charm->state, (size_t)b);
    s_app->event(type, a, b);
}
static void app_passes(int ms)
{
    static int since;
    since += ms;
    if (s_fps && since >= 1000 / s_fps) {
        since = 0;
        s_app->frame((int32_t)s_now);
    }
}

static void app_open(const app_t *app)
{
    s_app = app;
    s_now = s_charm->now;
    view_open();
    app->start();
    run(300);
    if (!s_slow_load) return;
    int kind = s_charm->kind;   /* nothing changes until what was saved is known */
    int64_t at = s_charm->at;
    key(GADGET_BUTTON_PRIMARY);
    run(300);
    assert(s_charm->kind == kind && s_charm->at == at && !s_charm->saves);
    muse_apps_post(GADGET_EV_DONE, 7, s_charm->size ? s_charm->size : GADGET_ERR_NOT_FOUND);
    run(10);
}

/* Opens app, lets steps work it, closes it (or not: the battery is empty); then the charm goes on without it for a while. */
static void visit_and(bool close, const app_t *app, void (*steps)(void), int then_s)
{
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        app_open(app);
        steps();
        if (close && app->stop) app->stop(GADGET_STOP_USER);
        s_charm->now = s_now;
        view_close();
        exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    if (status) {
        fprintf(stderr, "%s failed\n", app->name);
        exit(1);
    }
    s_charm->now += (uint32_t)then_s * 1000;
}
static void visit(const app_t *app, void (*steps)(void), int then_s) { visit_and(true, app, steps, then_s); }

static void charm_new(void) { memset(s_charm, 0, sizeof(*s_charm)); }
static void swipe_back(void) { press(120, 440, 360, 440); }
static void screen(int state) { muse_apps_post(GADGET_EV_SCREEN, state, 0); run(10); }

#define PLAY "\xEE\x80\xB7"
#define PAUSE "\xEE\x80\xB4"
#define SKIP "\xEE\x81\x84"
#define RESET "\xEF\x81\x93"
#define CHECK "\xEE\x97\x8A"
#define CLOSE "\xEE\x97\x8D"

/* The time, give or take what the taps before it took. */
static void about(int minutes, int seconds)
{
    char text[24];
    for (int s = minutes * 60 + seconds - 3; s <= minutes * 60 + seconds + 3; s++) {
        snprintf(text, sizeof(text), "%02d:%02d", s / 60, s % 60);
        if (shows(text)) return;
    }
    see("a time close to it");
}

/* ---- Pomodoro ---- */

static void pomodoro_first(void)
{
    see("Focus");
    see("25:00");
    tap(PLAY);
    see(PAUSE);
    assert(s_ambient && s_charm->kind == GADGET_KEEP_COUNTDOWN && !strcmp(s_charm->text, "Focus Done"));
}
static void pomodoro_running(void)
{
    see(PAUSE);
    about(14, 59);
    assert(s_ambient);
    tap(PAUSE);
    see(PLAY);
    assert(!s_ambient && s_charm->kind == GADGET_KEEP_NONE && s_charm->saves == 1);
}
static void pomodoro_paused(void)
{
    see(PLAY);
    about(14, 58);
    tap(PLAY);
}
static void pomodoro_over(void)
{
    see("Short Break");   /* waits to be started, and stays quiet: the charm has said it */
    see("05:00");
    see(PLAY);
    assert(!s_charm->notes && s_charm->kind == GADGET_KEEP_NONE);
    key(GADGET_BUTTON_PRIMARY);
    see(PAUSE);
    assert(!strcmp(s_charm->text, "Break Done"));
    run(5 * 60 * 1000 + 300);
    see("Focus");
    assert(s_charm->notes == 4 && s_charm->kind == GADGET_KEEP_NONE);   /* open, it says so itself */
    run(61000);
    assert(s_charm->notes == 8);
    key(GADGET_BUTTON_PRIMARY);
    tap(SKIP);
    see("Go to Break?");
    key(GADGET_BUTTON_SECONDARY);
    see("Focus");
    tap(SKIP);
    see("Go to Break?");
    press(364, 328, 364, 328);   /* a second tap in the same place */
    see("Focus");
    tap(SKIP);
    key(GADGET_BUTTON_PRIMARY);
    see("Short Break");
    tap(SKIP);   /* nothing to lose: no question */
    see("Focus");
    tap(RESET);
    see("Start Over?");
    press(116, 328, 356, 328);   /* starts on the cancel button, and presses nothing: Back */
    see("Focus");
    tap(RESET);
    tap(CHECK);
    see("Focus");
    tap(RESET);   /* nothing left to clear */
    see("Focus");
    assert(!s_exited);
    swipe_back();
    assert(s_exited);
}

/* ---- Timer ---- */

static void timer_first(void)
{
    see("Timer");
    key(GADGET_BUTTON_PRIMARY);   /* there is no last one to start again */
    run(1000);
    see("Custom");
    assert(s_charm->kind == GADGET_KEEP_NONE && !s_awake);
    tap("Custom");
    see("min");
    swipe_back();
    assert(!s_exited);
    tap("3 min");
    see("Timer");
    see(PAUSE);
    assert(s_charm->kind == GADGET_KEEP_COUNTDOWN && !strcmp(s_charm->text, "Time's Up"));
    run(1000);
    tap(PAUSE);
    see("Paused");
    assert(s_charm->kind == GADGET_KEEP_NONE && !s_ambient);
    run(60000);
    about(2, 58);
}
static void timer_paused(void)
{
    see("Paused");
    about(2, 58);
    key(GADGET_BUTTON_PRIMARY);
    see("Timer");
    screen(2);
    see("min");
    see("Timer");   /* whose time it is */
    assert(!shows(PAUSE));
    screen(1);
    see(PAUSE);
}
static void timer_running(void)
{
    see(PAUSE);
    about(1, 56);
    run(60 * 1000);
    screen(2);
    see("1");
    screen(1);
    about(0, 56);
    run(60 * 1000);
    see("Time's Up");
    see("03:00");
    assert(s_awake && s_charm->notes >= 3 && s_charm->notes <= 6 && s_charm->kind == GADGET_KEEP_NONE);
    run(60000);
    assert(!s_awake && s_charm->notes == 32);
    tap(RESET);   /* again */
    see(PAUSE);
    assert(s_charm->kind == GADGET_KEEP_COUNTDOWN);
    run(3 * 60 * 1000 + 300);
    int notes = s_charm->notes;
    key(GADGET_BUTTON_PRIMARY);   /* the first press is only for the ringing */
    see("Time's Up");
    assert(!s_awake);
    tap(CHECK);
    see("5 min");
    run(10000);
    assert(!s_awake && s_charm->notes <= notes + 3);
    tap("1 min");
}
static void timer_over(void)
{
    see("Time's Up");
    see("01:00");
    run(5000);
    assert(!s_awake && s_charm->kind == GADGET_KEEP_NONE);
    tap(CHECK);
    see("10 min");
    tap("10 min");
    tap(CLOSE);
    key(GADGET_BUTTON_PRIMARY);   /* the last one again */
    about(9, 59);
    tap(CLOSE);
    see("10 min");
    assert(s_charm->kind == GADGET_KEEP_NONE);
    tap("Custom");
    tap(CHECK);   /* the wheels start at the last one */
    about(9, 59);
    tap(CLOSE);
    tap("Custom");
    press(364, 260, 364, 180);   /* seconds on */
    press(240, 180, 240, 260);   /* minutes back */
    tap(CHECK);
    see(PAUSE);
    int s = sys_kept() / 1000;
    assert(s / 60 < 10 && s / 60 >= 5 && s % 60 > 0);
}
/* Pause, just as it's over but before the app has seen it: that's what it says. */
static void timer_pause_late(void)
{
    s_charm->at = s_now;
    key(GADGET_BUTTON_PRIMARY);
    see("Time's Up");
    key(GADGET_BUTTON_PRIMARY);   /* the first press is only for the ringing */
    see("Time's Up");
    assert(!s_awake);
}
static void timer_unused(void)
{
    int saves = s_charm->saves;
    see("Timer");
    swipe_back();
    assert(s_exited && s_charm->saves == saves);
}

/* ---- Stopwatch ---- */

static bool label_has(lv_obj_t *o, const char *text)
{
    if (lv_obj_check_type(o, &lv_label_class) && strstr(lv_label_get_text(o), text)) return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (label_has(lv_obj_get_child(o, i), text)) return true;
    return false;
}

static void stopwatch_first(void)
{
    see("00:00");
    see(".00");
    tap("Reset");   /* nothing to reset */
    tap("Start");
    see("Stop");
    assert(s_fps && s_ambient && s_charm->kind == GADGET_KEEP_STOPWATCH);
    run(9000);
    tap("Lap");
    run(5000);
    tap("Lap");
}
static void stopwatch_running(void)
{
    see("Stop");
    about(1, 15);
    screen(2);
    see("min");
    assert(!s_fps && !shows("Stop"));
    run(60000);
    see("2");
    see("Stopwatch");
    screen(1);
    see("Lap");
    tap("Stop");
    assert(!s_fps && !s_ambient && s_charm->kind == GADGET_KEEP_NONE);
}
static void stopwatch_stopped(void)
{
    see("Start");
    about(2, 16);
    for (int i = 0; i < 70; i++) {
        key(GADGET_BUTTON_PRIMARY);
        tap("Lap");
        key(GADGET_BUTTON_PRIMARY);
    }
    tap("Reset");
    see("Reset Laps?");
    tap(CLOSE);
    assert(label_has(s_root, "Lap 70"));
    tap("Reset");
    swipe_back();
    see("Start");
    assert(!s_exited && label_has(s_root, "Lap 70"));
    tap("Reset");
    key(GADGET_BUTTON_PRIMARY);
    see("00:00");
    assert(!label_has(s_root, "Lap ") && s_charm->kind == GADGET_KEEP_NONE);
    tap("Start");
    tap("Stop");
    tap("Reset");   /* no laps to lose */
    see("00:00");
    swipe_back();
    assert(s_exited);
}

/* An empty battery, or a crash: no app gets to say goodbye. */
static void lap_and_stop(void)
{
    tap("Start");
    run(2000);
    tap("Lap");
    run(1000);
    tap("Stop");
}
static void lap_kept(void)
{
    about(0, 3);
    see("Reset");
    assert(label_has(s_root, "Lap 01   00:02"));
    tap("Start");
    tap("Lap");
    screen(0);
}
static void laps_kept(void)
{
    see("Lap");
    assert(label_has(s_root, "Lap 01   00:02") && label_has(s_root, "Lap 02"));
}
static void pause_timer(void)
{
    tap("3 min");
    tap(PAUSE);
}
static void timer_kept(void)
{
    see("Paused");
    about(2, 59);
}
static void start_five(void) { tap("5 min"); }
static void five_goes_on(void) { see(PAUSE); about(3, 59); }
static void pomodoro_goes_on(void) { see(PAUSE); about(23, 59); }

/* The flash takes no save at first. The app doesn't try again by itself, but when it closes, though nothing changed. */
static void unsaved(void (*steps)(void))
{
    s_full = true;
    steps();
    run(1000);
    assert(s_charm->saves == 1 && !s_charm->size);
    s_full = false;
}
static void lap_unsaved(void) { unsaved(lap_and_stop); }
static void timer_unsaved(void) { unsaved(pause_timer); }
static void pomodoro_skip(void) { tap(SKIP); see("Short Break"); }
static void pomodoro_unsaved(void) { unsaved(pomodoro_skip); }
static void pomodoro_break(void) { see("Short Break"); see(PLAY); }
static void break_unsaved(void) { unsaved(pomodoro_skip); s_full = true; tap(PLAY); assert(s_charm->saves == 2); s_full = false; }
static void break_goes_on(void) { see("Short Break"); see(PAUSE); about(3, 59); assert(s_charm->saves == 3); }

static void saved(int save, int result) { muse_apps_post(GADGET_EV_DONE, 7 + save, result); run(10); }
/* Another save before the first one's answer: only the last one's counts. */
static void saves_overlap(void)
{
    s_slow_save = true;
    lap_and_stop();
    lap_and_stop();
    assert(s_charm->saves == 2);
    saved(1, GADGET_ERR_FAILED);
    saved(2, 0);
    screen(0);
    assert(s_charm->saves == 2);
    screen(1);
    lap_and_stop();
    lap_and_stop();
    saved(3, 0);
    saved(4, GADGET_ERR_FAILED);
    screen(0);
    assert(s_charm->saves == 5);
    saved(5, 0);
}

/* ---- Calculator ---- */

/* Presses keys: digits and . + - * / = % as they are, C is AC, ~ is +/- and < deletes. */
static void keys(const char *s)
{
    for (; *s; s++) {
        char digit[] = { *s, 0 };
        tap(*s == '+' ? "\xEE\x85\x85" : *s == '-' ? "\xEE\x85\x9B" : *s == '*' ? CLOSE : *s == '/' ? ":" :
            *s == '<' ? "\xEE\x85\x8A" : *s == 'C' ? "AC" : *s == '~' ? "+/-" : digit);
    }
}

static void count(void) { keys("12"); screen(0); }
static void count_kept(void) { see("12"); }
static void count_unsaved(void) { unsaved(count); }

static void calculator_sums(void)
{
    static const struct { const char *keys, *shown; } SUMS[] = {
        { "2+3*4=", "14" }, { "2*3+4=", "10" }, { "2+3+", "5" }, { "10-4/2-1=", "7" },
        { "2+3+*4=", "14" }, { "8/*2=", "16" }, { "5+=", "5" }, { "2+3=4+1=", "5" },   /* a changed mind */
        { "0.1+0.2=", "0.3" }, { "1/3=", "0.33333333333" }, { "1/3*3=", "1" }, { "2/3=*3=", "2" },
        { "999999*1000=", "999,999,000" }, { "1234.50", "1,234.50" }, { "1234.5+0=", "1,234.5" },
        { "1234567890123", "123,456,789,012" }, { "0.123456789019", "0.12345678901" }, { "007", "7" }, { "1..5", "1.5" },
        { "999999999999+1=", "Error" }, { "999999999999*10=+7=", "7" }, { "5/0=", "Error" }, { "0/0=", "Error" }, { "5/0+", "Error" },
        { "100+10%=", "110" }, { "80-15%=", "68" }, { "50%", "0.5" }, { "200*10%=", "20" }, { "100+2*10%=", "100.2" },
        { "5~", "-5" }, { "~5", "-5" }, { "5~~", "5" }, { "3-5=~", "2" }, { "1234~", "-1,234" }, { "9*3~=", "-27" },
        { "12.5<", "12." }, { "12.5<<<", "1" }, { "12<<<", "0" }, { "5~<", "0" }, { "12+<", "12" }, { "12+<3=", "3" },
        { "2+3*<=", "5" }, { "5/0=<", "0" },
    };
    for (size_t i = 0; i < sizeof(SUMS) / sizeof(SUMS[0]); i++) {
        keys("C");
        keys(SUMS[i].keys);
        if (!shows(SUMS[i].shown)) fprintf(stderr, "%s is wrong\n", SUMS[i].keys);
        see(SUMS[i].shown);
    }
    keys("C1/8");
    key(GADGET_BUTTON_PRIMARY);
    see("0.125");
}
static void swipe_next(void) { press(360, 30, 120, 30); }
static void calculator_tips(void)
{
    see("0");
    swipe_next();
    see("Type the bill first");
    see("10%");
    assert(!shows("0.00"));
    key(GADGET_BUTTON_SECONDARY);
    keys("48.5");
    swipe_next();
    see("Tip on 48.50");
    static const char *const ONE[] = { "10%", "4.85", "53.35", "15%", "7.28", "55.78", "18%", "8.73", "57.23", "20%", "9.70", "58.20", "1 person" };
    for (size_t i = 0; i < sizeof(ONE) / sizeof(ONE[0]); i++) see(ONE[i]);
    assert(!shows("Each"));
    key(GADGET_BUTTON_PRIMARY);
    tap("\xEE\x85\x9B");   /* nobody can't share it */
    see("1 person");
    tap("\xEE\x85\x85");
    static const char *const TWO[] = { "Each", "2 people", "26.68", "27.89", "28.62", "29.10", "53.35" };
    for (size_t i = 0; i < sizeof(TWO) / sizeof(TWO[0]); i++) see(TWO[i]);
    tap("\xEE\x85\x9B");
    see("1 person");
    muse_apps_post(GADGET_EV_UI, s_clicked, GADGET_UI_CLICKED);   /* a tap from before it was greyed */
    run(10);
    see("1 person");
    for (int i = 0; i < 20; i++) tap("\xEE\x85\x85");
    see("20 people");
    press(120, 30, 360, 30);   /* back, and an operator goes on waiting */
    assert(!s_exited);
    see("48.5");
    keys("+1.5");
    swipe_next();
    see("Tip on 1.50");
    see("20 people");
    key(GADGET_BUTTON_SECONDARY);
    keys("=");
    see("50");
    keys("C8000");
    swipe_next();
    see("Tip on 8,000.00");
    see("9,600.00");
    key(GADGET_BUTTON_SECONDARY);
    keys("C8000.01");
    swipe_next();
    see("Up to 8,000 only");
    key(GADGET_BUTTON_SECONDARY);
    keys("C5~");
    swipe_next();
    see("Type the bill first");
    key(GADGET_BUTTON_SECONDARY);
    keys("C1/3=");
    swipe_next();
    see("Tip on 0.33");
    see("0.03");
    key(GADGET_BUTTON_SECONDARY);
    see("0.33333333333");
    keys("*3=");
    see("1");
}
static void calculator_again(void)
{
    int saves = s_charm->saves;
    see("0.125");
    assert(saves == 1);
    keys("*8=");
    see("1");
    keys("/8=");
    press(120, 30, 360, 30);   /* over the number: only the charm keeps a swipe from the key under its start */
    assert(s_exited && s_charm->saves == saves);
}

/* ---- World Clock ---- */

static void reach(const char *text)
{
    for (int i = 0; i < 20 && !shows(text); i++) press(240, 340, 240, 200);
    see(text);
}
#define ADD_ICON "\xEE\x85\x85"
#define LIST_ICON "\xEE\x89\x81"
#define DELETE_ICON "\xEE\xA1\xB2"
static bool on_map(void) { return shows(LIST_ICON); }
/* From the map, the list or the first screen. */
static void add_city(const char *region, const char *city)
{
    if (on_map()) {
        tap(ADD_ICON);
    } else {
        reach("Add City");
        tap("Add City");
    }
    reach(region);
    tap(region);
    if (!city) return;
    reach(city);
    tap(city);
}
static void to_list(void)
{
    assert(on_map());
    tap(LIST_ICON);
    see("World Clock");
}
static void worldclock_first(void)
{
    see("See the time in other cities.");
    key(GADGET_BUTTON_PRIMARY);
    see("Africa");
    swipe_back();
    see("See the time in other cities.");
    add_city("Asia", "Tokyo");
    see("Tokyo");   /* on the map, which moved there */
    see("23:41");
    see("Now");
    add_city("Asia", "Kathmandu");
    assert(on_map());
    see("20:26");
    press(240, 300, 240, 100);
    see("World Clock");
    see("New York");
    see("Here, Thu, Dec 24");
    see("09:41");
    see("+10:45 h");
    add_city("America", "Los Angeles");   /* from the list, back to it */
    see("World Clock");
    see("06:41");
    see("-3 h");
    run(60000);
    see("06:42");
    swipe_back();
    assert(on_map() && !s_exited);
    key(GADGET_BUTTON_PRIMARY);
    see("World Clock");
}
/* As quick as a finger is, then `ms` for the map to glide. All the while it shows the map's grays, not what is behind its end. */
static void flick(int way, int ms)
{
    for (int t = 0; t < 60 + ms; t += 10) {
        s_down = t < 60;
        if (s_down) s_finger = (lv_point_t){ 240 + way * (t - 30) * 7, 200 };
        run(10);
        for (int x = 2; x < SIZE; x += SIZE - 5) {
            uint16_t c = s_frame[380 * SIZE + x];
            assert(c >> 11 == (c & 31));
        }
    }
}
/* The map goes around both ways, and the time with the bar. */
static void worldclock_map(void)
{
    see("New York");
    see("09:42");
    for (int way = 0; way < 2; way++) {
        int seen = 0;
        for (int i = 0; i < 16; i++) {   /* each 300 px: five turns */
            press(way ? 390 : 90, 200, way ? 90 : 390, 200);
            run(1500);
            assert(on_map() && !s_exited);
            seen += shows("New York");
        }
        assert(seen >= 5 && seen < 14);
    }
    for (int i = 0; i < 60; i++) flick(i < 30 ? 1 : -1, i % 10 ? 60 : 1500);
    press(240, 200, 240, 200);
    s_finger = (lv_point_t){ 90, 200 }, s_down = true;   /* a finger that rests before it moves on */
    run(5000);
    flick(1, 1500);
    run(1500);
    for (int i = 0; i < 12 && !shows("Tokyo"); i++) press(390, 200, 240, 200), run(1500);
    press(340, 200, 240, 200);   /* its time too */
    run(1500);
    press(240, 420, 248, 420);   /* near its middle it stays now */
    assert(shows(ADD_ICON) && !shows("Here at 09:45"));
    press(240, 420, 252, 420);
    see("Here at 09:45");
    press(252, 420, 316, 420);
    see("Here at 13:45");
    see("03:45 Fri");
    tap("Tokyo");
    see("Fri, Dec 25");
    see("03:45");   /* the same moment */
    see("13:45 here");
    swipe_back();
    see("Here at 13:45");
    press(316, 420, 440, 420);   /* our own day is another now, and Tokyo's is the same */
    see("Here at 21:30");
    press(440, 420, 40, 420);
    see("Here at 21:45 Wed");
    see("11:45 Thu");
    tap("Now");
    see(ADD_ICON);
    see("Now");
    press(240, 420, 316, 420);
    key(GADGET_BUTTON_PRIMARY);
    see(ADD_ICON);
    assert(!shows("03:45 Fri"));
    tap("Tokyo");
    tap(DELETE_ICON);
    assert(on_map() && !shows("Tokyo"));
    add_city("Asia", "Tokyo");
    see("Tokyo");
    add_city("UTC", NULL);   /* it has no place, so the list shows it */
    see("World Clock");
    reach("UTC");
    tap("UTC");
    tap(DELETE_ICON);
    see("World Clock");
    swipe_back();
    assert(on_map() && !s_exited);
    press(200, 200, 440, 200);
    assert(!s_exited);
    press(20, 200, 260, 200);   /* only from the edge */
    assert(s_exited);
}
static void add_tokyo(void) { add_city("Asia", "Tokyo"); }
static void tokyo_unsaved(void) { unsaved(add_tokyo); }
static void tokyo_kept(void) { to_list(); reach("Tokyo"); }
static void worldclock_city(void)
{
    to_list();
    reach("Tokyo");
    tap("Tokyo");
    see("Thu, Dec 24");
    see("14 h ahead");
    see("Now");
    press(240, 322, 290, 322);   /* the bar's middle, 3 hours on */
    see("Fri, Dec 25");
    see("02:30");
    see("12:30 here");
    press(290, 322, 60, 322);   /* a drag to the left end is no swipe, nor is one to the right */
    see("Thu, Dec 24");
    press(60, 322, 440, 322);
    see("Now");
    key(GADGET_BUTTON_PRIMARY);
    see("14 h ahead");
    see("Thu, Dec 24");
    swipe_back();
    see("World Clock");
    assert(!s_exited);
    reach("Kathmandu");
    tap("Kathmandu");
    see("10:45 h ahead");
    tap(DELETE_ICON);
    see("World Clock");
    see("Los Angeles");
    assert(!shows("Kathmandu"));
    int saves = s_charm->saves;   /* the removal is kept at once */
    screen(0);
    assert(s_charm->saves == saves);
    screen(1);
}
static void worldclock_full(void)
{
    static const char *const MORE[][2] = { { "Africa", "Cairo" }, { "Asia", "Kolkata" }, { "Europe", "London" },
        { "Europe", "Paris" }, { "UTC", NULL }, { "Pacific", "Auckland" } };
    for (size_t i = 0; i < sizeof(MORE) / sizeof(MORE[0]); i++) add_city(MORE[i][0], MORE[i][1]);
    reach("Auckland");
    see("+18 h, Fri");
    press(240, 340, 240, 100);
    assert(!shows("Add City"));
    key(GADGET_BUTTON_PRIMARY);
    see("Auckland");
    swipe_back();
    assert(on_map() && !shows(ADD_ICON));
}
/* The charm goes by its phone's time, which has no place. */
static void worldclock_phone(void)
{
    assert(on_map() && !shows("New York"));
    to_list();
    see("Here");
    see("Here, Thu, Dec 24");
}
static void worldclock_damaged(void)
{
    static const char WAITS[] = "The time isn't set yet. See Settings, Date & Time.";
    see(WAITS);
    key(GADGET_BUTTON_PRIMARY);
    s_no_time = false;
    s_no_zone = true;
    run(1100);
    see(WAITS);
    s_no_zone = false;
    run(1100);
    see("See the time in other cities.");
    swipe_back();
    assert(s_exited);
}

/* ---- Alarm ---- */

#define ALARM_AT(h, m, days, on) (((h) * 60 + (m)) | (days) << 16 | (on) << 24)
enum { WORKDAYS = 31, ALL_DAYS = 127 };

static void alarms_are(int count, int32_t a, int32_t b, int32_t c)
{
    const int32_t want[] = { a, b, c };
    assert(s_charm->alarm_count == count && !memcmp(s_charm->alarms, want, (size_t)count * 4));
}
/* A wheel's next row. */
static void turn(int x) { press(x, 216, x, 152); run(600); }
/* The switch in the row that says text. */
static void turn_on_or_off(const char *text)
{
    char selector[40];
    int x, y;
    snprintf(selector, sizeof(selector), "text=%s", text);
    assert(muse_ui_query_point(selector, &x, &y));
    press(400, y, 400, y);
}

static void alarm_first(void)
{
    see("No alarms yet.");
    key(GADGET_BUTTON_PRIMARY);
    see("hr");
    key(GADGET_BUTTON_SECONDARY);
    see("No alarms yet.");
    alarms_are(0, 0, 0, 0);
    tap("Add Alarm");
    turn(168);
    tap(CHECK);
    see("08:00");
    see("Once");
    alarms_are(1, ALARM_AT(8, 0, 0, 1), 0, 0);
    tap("Repeat");
    tap("Tuesday");
    alarms_are(1, ALARM_AT(8, 0, 2, 1), 0, 0);
    tap("Monday");
    tap("Tuesday");
    tap("Wednesday");
    swipe_back();
    see("Mon, Wed");
    tap("Time");
    turn(312);
    swipe_back();   /* without the check */
    see("08:00");
    alarms_are(1, ALARM_AT(8, 0, 5, 1), 0, 0);
    tap("Time");
    turn(312);
    key(GADGET_BUTTON_PRIMARY);
    see("08:01");
    swipe_back();
    see("Alarm");
    key(GADGET_BUTTON_PRIMARY);
    tap(CHECK);   /* 7:00: first in the list */
    alarms_are(2, ALARM_AT(7, 0, 0, 1), ALARM_AT(8, 1, 5, 1), 0);
}
static void alarm_switches(void)
{
    turn_on_or_off("08:01");
    alarms_are(2, ALARM_AT(7, 0, 0, 1), ALARM_AT(8, 1, 5, 0), 0);
    press(200, 200, 380, 200);   /* a swipe over a row presses nothing */
    alarms_are(2, ALARM_AT(7, 0, 0, 1), ALARM_AT(8, 1, 5, 0), 0);
    assert(s_exited);
    s_exited = false;
    s_charm->alarms[0] = ALARM_AT(7, 0, 0, 0);   /* it rang */
    run(1200);
    turn_on_or_off("08:01");
    alarms_are(2, ALARM_AT(7, 0, 0, 0), ALARM_AT(8, 1, 5, 1), 0);
    tap("07:00");
    tap("Repeat");
    reach("Sunday");
    tap("Sunday");   /* a day turns it on */
    swipe_back();
    alarms_are(2, ALARM_AT(7, 0, 64, 1), ALARM_AT(8, 1, 5, 1), 0);
    tap("Delete");
    alarms_are(1, ALARM_AT(8, 1, 5, 1), 0, 0);
    s_no_room = true;
    turn_on_or_off("08:01");
    see("Not saved. Stop a timer or stopwatch, then try again.");
    key(GADGET_BUTTON_SECONDARY);
    see("08:01");
    alarms_are(1, ALARM_AT(8, 1, 5, 1), 0, 0);
    s_no_room = false;
    for (int i = 0; i < 9; i++) {
        key(GADGET_BUTTON_PRIMARY);
        if (i < 7) key(GADGET_BUTTON_PRIMARY);
        swipe_back();
    }
    assert(s_charm->alarm_count == 8);   /* and no more */
}
static void alarm_noon(void)
{
    s_clock_24h = false;
    tap("Add Alarm");
    turn(376);
    tap(CHECK);
    see("7:00 PM");
    tap("Time");
    for (int i = 0; i < 5; i++) turn(104);
    tap(CHECK);
    see("12:00 PM");
    alarms_are(1, ALARM_AT(12, 0, 0, 1), 0, 0);
    tap("Time");
    press(376, 152, 376, 230);
    run(600);
    tap(CHECK);
    see("12:00 AM");
    alarms_are(1, ALARM_AT(0, 0, 0, 1), 0, 0);
}
static void alarm_waiting(void)
{
    see("The time isn't set yet. See Settings, Date & Time.");
    key(GADGET_BUTTON_PRIMARY);
    s_no_time = false;
    run(1100);
    see("No alarms yet.");
}

static void flow(void)
{
    visit(&POMODORO, pomodoro_first, 600 - 1);
    visit(&POMODORO, pomodoro_running, 3600);
    visit(&POMODORO, pomodoro_paused, 3600);
    visit(&POMODORO, pomodoro_over, 0);
    charm_new();
    visit(&TIMER, timer_first, 3600);
    visit(&TIMER, timer_paused, 60);
    visit(&TIMER, timer_running, 3600);
    visit(&TIMER, timer_over, 0);
    visit(&TIMER, timer_pause_late, 0);
    charm_new();
    visit(&TIMER, timer_unused, 0);
    charm_new();
    visit(&STOPWATCH, stopwatch_first, 60);
    visit(&STOPWATCH, stopwatch_running, 3600);
    visit(&STOPWATCH, stopwatch_stopped, 0);
    charm_new();
    charm_new();
    visit_and(false, &STOPWATCH, lap_and_stop, 60);
    visit_and(false, &STOPWATCH, lap_kept, 60);
    visit(&STOPWATCH, laps_kept, 0);
    charm_new();
    visit_and(false, &TIMER, pause_timer, 60);
    visit(&TIMER, timer_kept, 0);
    charm_new();
    visit_and(false, &CALCULATOR, count, 60);
    visit(&CALCULATOR, count_kept, 0);
    static const struct { const app_t *app; void (*unsaved)(void), (*kept)(void); } FAILED[] = {
        { &STOPWATCH, lap_unsaved, lap_kept }, { &TIMER, timer_unsaved, timer_kept }, { &POMODORO, pomodoro_unsaved, pomodoro_break },
        { &CALCULATOR, count_unsaved, count_kept }, { &WORLDCLOCK, tokyo_unsaved, tokyo_kept },
    };
    for (size_t i = 0; i < sizeof(FAILED) / sizeof(FAILED[0]); i++) {
        charm_new();
        visit(FAILED[i].app, FAILED[i].unsaved, 0);
        assert(s_charm->saves == 2);
        visit(FAILED[i].app, FAILED[i].kept, 0);
    }
    charm_new();
    visit(&POMODORO, break_unsaved, 60);
    visit(&POMODORO, break_goes_on, 0);
    charm_new();
    visit(&STOPWATCH, saves_overlap, 0);
    assert(s_charm->saves == 5);
    charm_new();
    visit(&TIMER, start_five, 60);
    s_charm->saves = 0;
    s_slow_load = true;
    visit(&TIMER, five_goes_on, 0);
    charm_new();
    visit(&POMODORO, pomodoro_first, 60);
    s_charm->saves = 0;
    visit(&POMODORO, pomodoro_goes_on, 0);
    s_slow_load = false;
    charm_new();
    visit(&CALCULATOR, calculator_sums, 3600);
    visit(&CALCULATOR, calculator_again, 0);
    assert(s_charm->saves == 1);   /* the same number */
    charm_new();
    visit(&CALCULATOR, calculator_tips, 0);
    charm_new();
    visit(&WORLDCLOCK, worldclock_first, 0);
    visit(&WORLDCLOCK, worldclock_map, 0);
    visit(&WORLDCLOCK, worldclock_city, 0);
    visit(&WORLDCLOCK, worldclock_full, 0);
    s_phone_zone = true;
    visit(&WORLDCLOCK, worldclock_phone, 0);
    s_phone_zone = false;
    s_charm->state[4] = 99;   /* that many cities */
    s_no_time = true;
    visit(&WORLDCLOCK, worldclock_damaged, 0);
    charm_new();
    visit(&ALARM, alarm_waiting, 0);
    s_no_time = false;
    visit(&ALARM, alarm_first, 0);
    visit(&ALARM, alarm_switches, 0);
    charm_new();
    visit(&ALARM, alarm_noon, 0);
    printf("ok\n");
}

static void scene(const char *name)
{
    if (!strncmp(name, "alarm", 5)) {
        const char *of = name + 5;
        s_clock_24h = !strcmp(of, "-24h") || !strcmp(of, "-time-24h");
        if (strcmp(of, "-new")) {
            const int32_t alarms[] = { ALARM_AT(6, 30, WORKDAYS, 1), ALARM_AT(7, 15, ALL_DAYS - 64, 0), ALARM_AT(9, 0, 96, 1),
                                       ALARM_AT(12, 0, 47, 1), ALARM_AT(22, 45, 0, 1) };
            memcpy(s_charm->alarms, alarms, sizeof(alarms));
            s_charm->alarm_count = 5;
        }
        app_open(&ALARM);
        if (!strcmp(of, "-more")) press(200, 400, 200, 80), run(800);
        if (!strcmp(of, "-one") || !strcmp(of, "-repeat")) tap("6:30 AM");
        if (!strcmp(of, "-repeat")) tap("Repeat");
        if (!strncmp(of, "-time", 5)) key(GADGET_BUTTON_PRIMARY);
        if (!strcmp(of, "-failed")) s_no_room = true, turn_on_or_off("6:30 AM");
        return;
    }
    if (!strncmp(name, "pomodoro", 8)) {
        app_open(&POMODORO);
        tap(PLAY);
        run(5 * 60 * 1000);
        if (!strcmp(name, "pomodoro-dim")) screen(2);
    } else if (!strncmp(name, "timer", 5)) {
        app_open(&TIMER);
        if (!strcmp(name, "timer")) return;
        if (!strcmp(name, "timer-custom")) { tap("Custom"); return; }
        tap("10 min");
        run(!strcmp(name, "timer-over") ? 10 * 60 * 1000 : 3 * 60 * 1000);
        if (!strcmp(name, "timer-paused")) tap(PAUSE);
        if (!strcmp(name, "timer-dim")) screen(2);
    } else if (!strncmp(name, "calculator", 10)) {
        app_open(&CALCULATOR);
        if (!strncmp(name, "calculator-tip", 14)) {
            keys(!strcmp(name, "calculator-tips-most") ? "8000" : "48.5");
            swipe_next();
            if (strcmp(name, "calculator-tip")) tap("\xEE\x85\x85");
        } else {
            keys(!strcmp(name, "calculator") ? "1234.5*" : "123456789012~");
        }
    } else if (!strncmp(name, "worldclock", 10)) {
        const char *of = name + 10;
        s_no_time = !strcmp(of, "-waiting");
        s_clock_24h = strcmp(of, "-12h") && strcmp(of, "-city") && strcmp(of, "-map");
        app_open(&WORLDCLOCK);
        if (s_no_time || !strcmp(of, "-new")) return;
        add_city("Asia", "Tokyo");
        if (!strcmp(of, "-regions") || !strcmp(of, "-add")) {
            tap(ADD_ICON);
            if (!strcmp(of, "-add")) tap("America");
            return;
        }
        add_city("Europe", "London");
        add_city("America", "Buenos Aires");
        if (!strncmp(of, "-map", 4)) {
            add_city("America", "Los Angeles");
            add_city("America", "Sao Paulo");
            add_city("Asia", "Singapore");
            add_city("Australia", "Sydney");
            add_city("Pacific", "Honolulu");
            press(200, 200, 290, 200);
            run(1500);
            if (!strcmp(of, "-map-shifted")) press(240, 420, 316, 420);
            for (int i = 0; i < 2 && !strcmp(of, "-map-around"); i++) press(90, 200, 390, 200), run(1500);   /* over the Pacific */
            return;
        }
        to_list();
        if (!strcmp(of, "-more")) reach("Add City");
        if (!strcmp(of, "-city") || !strcmp(of, "-shifted")) {
            reach("Tokyo");
            tap("Tokyo");
            if (!strcmp(of, "-shifted")) press(240, 322, 290, 322);
        }
    } else {
        app_open(&STOPWATCH);
        if (!strcmp(name, "stopwatch")) return;
        tap("Start");
        for (int i = 0; i < 6; i++) {
            run(7000 + i * 1230);
            tap("Lap");
        }
        if (!strcmp(name, "stopwatch-hours")) run(3700 * 1000);
        tap("Stop");
        if (!strcmp(name, "stopwatch-reset")) tap("Reset");
        if (!strcmp(name, "stopwatch-dim")) {
            tap("Start");
            screen(2);
        }
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    s_charm = mmap(NULL, sizeof(*s_charm), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(s_charm != MAP_FAILED);
    if (!strcmp(argv[1], "flow")) {
        flow();
        return 0;
    }
    assert(argc == 3);
    scene(argv[1]);
    view_answer(argv[2]);
    return 0;
}
