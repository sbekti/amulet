/* Clawdmeter (apps/clawdmeter) on this LVGL, worked by a finger and the buttons (charm_app_sim.h). The computer's service
 * is a stand-in. "flow" walks through the app and "film" draws its character in each mood, with a private build's art if
 * CLAWD_ART is set. Any other scene draws one screen for tools/amulet/test_ui.py. */
#undef NDEBUG
#include <sys/wait.h>
#include <unistd.h>

#define CHARM_APP_CANVAS
#include "charm_app_sim.h"

void on_start(void);
void on_stop(int32_t reason);
void on_event(int32_t type, int32_t a, int32_t b);
static void app_event(int type, int a, int b) { on_event(type, a, b); }
static void app_passes(int ms) { (void)ms; }

/* ---- The computer ---- */

#define NOW 1797970387   /* 20:13:07 UTC */
#define AGO(s) (NOW - (s))
#define IN(s) (NOW + (s))
#define HOUR 3600
#define DAY (24 * HOUR)
static int s_answer = GADGET_ERR_FAILED, s_asked;
static char s_line[2][96];
static void *s_into;
static bool s_slow;
static int s_working[2];

static void claude(int state, int seen, int used, int reset, int week, int week_reset)
{
    snprintf(s_line[0], sizeof(s_line[0]), "%d %d %d %d %d %d %d", state, seen, s_working[0], used, reset, week, week_reset);
}
static void codex(int state, int seen, int used, int reset, int week, int week_reset)
{
    snprintf(s_line[1], sizeof(s_line[1]), "%d %d %d %d %d %d %d", state, seen, s_working[1], used, reset, week, week_reset);
}
static void healthy(void)
{
    s_answer = 0;
    claude(0, AGO(60), 25, IN(45 * 60), 40, IN(5 * DAY + 14 * HOUR));
    codex(0, AGO(60), 100, IN(2 * HOUR + 15 * 60), 63, IN(4 * DAY));
}

int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    assert(!strcmp(path, "/usage") && !offset && !s_into);
    s_asked++;
    int n = s_answer ? s_answer : snprintf(buf, (size_t)size, "1 %d -18000\n%s\n%s\n", NOW + (int)(s_now / 1000), s_line[0], s_line[1]);
    if (s_slow) s_into = buf;
    else muse_apps_post(GADGET_EV_DONE, 7, n);
    return 7;
}

/* ---- The charm ---- */

static bool s_battery = true, s_usb = true, s_ambient;
static int s_kept = -1, s_saves, s_addresses;
static int s_chimes;
int32_t dev_find(const char *n)
{
    assert(!strcmp(n, "usage") || !strcmp(n, "battery") || !strcmp(n, "speaker"));
    return *n == 'u' ? 1 : *n == 'b' ? 2 : 3;
}
int32_t dev_action(int32_t dev, const char *n) { assert(dev == 3 && !strcmp(n, "tone")); return 0; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    assert(dev == 2 && size >= 40);
    if (!s_battery) return GADGET_ERR_NOT_FOUND;
    ((float *)out)[2 + 3] = s_usb;
    return 4;
}
int32_t dev_call(int32_t dev, int32_t action, const void *p, int32_t len, const char *text)
{
    if (dev == 3) {
        s_chimes++;
        return 0;
    }
    assert(dev == 1 && !action && !p && !len && !*text);
    s_addresses++;
    return 0;
}
void sys_ambient(int32_t on) { s_ambient = on; }
int32_t state_local_save(const void *data, int32_t size) { assert(size == 4); memcpy(&s_kept, data, 4); s_saves++; return 9; }
static bool s_slow_load;   /* loaded() ends it */
static void *s_load_into;
static void loaded(void)
{
    if (s_kept >= 0) memcpy(s_load_into, &s_kept, 4);
    muse_apps_post(GADGET_EV_DONE, 8, s_kept >= 0 ? 4 : GADGET_ERR_NOT_FOUND);
}
int32_t state_local_load(void *buf, int32_t size)
{
    assert(size == 4);
    s_load_into = buf;
    if (!s_slow_load) loaded();
    return 8;
}
int32_t cv_fill(int32_t c, int32_t color) { return gadget_cv_fill(NULL, c, color); }
int32_t cv_rect(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, int32_t color)
{
    int32_t e = gadget_cv_rect(NULL, c, x, y, w, h, r, color);
    assert(!e);
    return e;
}
int32_t cv_pixels(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h, const void *data, int32_t len)
{
    int32_t e = gadget_cv_pixels(NULL, c, x, y, w, h, data, (uint32_t)len);
    assert(!e && x >= 0 && x + w <= 55);
    return e;
}
void image_set_scale(int32_t obj, int32_t scale) { lv_image_set_scale(muse_apps_ui_obj(obj), (uint32_t)scale); }
void image_set_antialias(int32_t obj, int32_t on) { lv_image_set_antialias(muse_apps_ui_obj(obj), on); }

/* ---- Working it ---- */

static void swipe_back(void) { press(120, 440, 360, 440); }
static void screen(int state) { muse_apps_post(GADGET_EV_SCREEN, state, 0); run(100); }

static void next_answer(void)
{
    for (int asked = s_asked; s_asked == asked; run(10)) {}
    run(100);
}

/* Codex was picked before. Opens the app for steps, closes it, and returns what is kept then. Each time is a process of its own. */
static int opening(void (*steps)(void))
{
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        s_kept = 1;
        s_slow_load = true;
        healthy();
        view_open();
        on_start();
        steps();
        on_stop(GADGET_STOP_USER);
        view_close();
        exit(10 + s_kept);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) >= 10);
    return WEXITSTATUS(status) - 10;
}
static void codex_waits(void) { s_working[1] = 2; healthy(); next_answer(); see("Codex"); see("Needs you"); }
static void only_loaded(void) { loaded(); run(100); see("Codex"); }
static void alert_first(void) { codex_waits(); loaded(); run(100); see("Codex"); screen(0); }
static void claude_alert_first(void) { s_working[0] = 2; healthy(); next_answer(); see("Needs you"); loaded(); run(100); see("Claude"); }
static void alert_later(void) { only_loaded(); codex_waits(); }
static void pick_claude(void) { key(GADGET_BUTTON_PRIMARY); see("Codex"); key(GADGET_BUTTON_PRIMARY); see("Claude"); }
static void picked_first(void) { pick_claude(); loaded(); run(100); see("Claude"); }
static void picked_same(void) { key(GADGET_BUTTON_PRIMARY); see("Codex"); loaded(); run(100); screen(0); assert(!s_saves); }
static void computer_first(void)
{
    press(400, 300, 160, 300);
    press(400, 300, 160, 300);
    see("Computer");
}
static void openings(void)
{
    assert(opening(only_loaded) == 1);
    assert(opening(alert_first) == 1);
    assert(opening(claude_alert_first) == 1);
    assert(opening(alert_later) == 1);
    assert(opening(picked_first) == 0);
    assert(opening(picked_same) == 1);
    assert(opening(pick_claude) == 0);   /* closed before the load ends */
    assert(opening(computer_first) == 1);
}

static void flow(void)
{
    /* No address yet, and the keyboard it asks for. */
    s_answer = GADGET_ERR_NOT_FOUND;
    run(6000);
    see("Connect your computer");
    see("Run amulet usage install there, then enter its address.");
    assert(!shows("Try Again"));
    tap("Enter Address");
    assert(s_addresses == 1);

    /* An address nobody answers at. */
    s_answer = GADGET_ERR_FAILED;
    run(6000);
    see("Can't reach your computer");
    tap("Change");
    assert(s_addresses == 2);
    see("Getting your limits...");
    next_answer();
    see("Can't reach your computer");
    s_answer = GADGET_ERR_OFFLINE;
    tap("Try Again");
    see("No Wi-Fi");

    /* The service has just started, then has the numbers. */
    s_answer = 0;
    claude(2, 0, -1, 0, -1, 0);
    codex(2, 0, -1, 0, -1, 0);
    run(6000);
    see("Getting your limits...");
    assert(!shows("Try Again") && !shows("Change"));
    healthy();
    run(6000);
    see("25%");
    see("Resets in 45m");
    see("40%");
    see("Resets in 5d 14h");
    see("15:13");
    s_clock_24h = false;
    run(6000);
    see("3:13");
    s_clock_24h = true;
    see("Too fast");

    /* The other account, each way there is. */
    tap("Claude");
    see("100%");
    see("Used up");
    see("Resets in 2h 15m");
    see("Too fast");
    assert(s_kept == -1);   /* not at each page: the flash wears */
    screen(0);
    assert(s_kept == 1);
    screen(1);
    key(GADGET_BUTTON_PRIMARY);
    see("Claude");
    press(240, 400, 240, 200);
    see("Codex");
    press(240, 200, 240, 400);
    see("Claude");
    press(400, 300, 160, 300);   /* Codex is the page on the right, as the dots show */
    see("Codex");
    press(400, 300, 160, 300);   /* and the computer the last one */
    see("Computer");
    see("Connected");
    assert(!shows("100%") && !shows("Try Again") && !shows("Enter Address") && s_kept == 1);   /* it opens with an account */
    press(400, 300, 160, 300);
    see("Computer");
    int addresses = s_addresses;
    tap("Change Address");
    assert(s_addresses == addresses + 1);
    swipe_back();
    see("Codex");
    press(400, 300, 160, 300);
    key(GADGET_BUTTON_SECONDARY);
    see("Codex");
    press(400, 300, 160, 300);
    key(GADGET_BUTTON_PRIMARY);
    see("Claude");
    press(430, 114, 190, 114);   /* one that starts on the name doesn't press it too */
    see("Codex");
    press(290, 114, 470, 114);
    see("Claude");
    assert(!s_exited);

    /* It asks every 5 s, and counts down between the answers. */
    int asked = s_asked;
    run(60000);
    assert(s_asked - asked >= 10 && s_asked - asked <= 12);
    see("Resets in 44m");

    /* One lost answer changes nothing. More turn the numbers gray, and they come back. */
    s_answer = GADGET_ERR_FAILED;
    next_answer();
    assert(!shows("Can't reach your computer"));
    next_answer();
    see("Can't reach your computer");
    see("25%");
    assert(!shows("Try Again"));
    press(400, 300, 160, 300);
    press(400, 300, 160, 300);   /* the numbers are in the way of the buttons, but not here */
    see("Can't reach your computer");
    see("Change");
    s_slow = true;
    next_answer();
    tap("Try Again");
    see("Getting your limits...");   /* not Connected before an answer says so */
    s_slow = false;
    s_into = NULL;
    muse_apps_post(GADGET_EV_DONE, 7, GADGET_ERR_FAILED);
    run(100);
    see("Can't reach your computer");
    healthy();
    tap("Try Again");
    see("Connected");
    tap("Change Address");
    see("Getting your limits...");
    s_answer = GADGET_ERR_FAILED;
    next_answer();
    see("Can't reach your computer");   /* at the first failure: the new address is wrong */
    healthy();
    next_answer();
    see("Connected");
    key(GADGET_BUTTON_PRIMARY);
    see("Claude");
    run(6000);
    assert(!shows("Can't reach your computer"));

    /* The service answers, but its numbers get old. */
    claude(0, AGO(1600) + (int)(s_now / 1000), 25, IN(45 * 60), 40, IN(5 * DAY));
    run(6000);
    see("Updated 27m ago");

    /* A service that starts again keeps the last numbers on the screen. */
    claude(2, 0, -1, 0, -1, 0);
    run(6000);
    see("25%");

    claude(1, NOW, -1, 0, -1, 0);
    run(6000);
    see("Signed out");
    see("Sign in again on your computer.");
    assert(!shows("Change"));

    /* A weekly plan, a period that hasn't started, and one that ends while it shows. */
    claude(0, NOW + 100, -1, 0, 12, IN(3 * DAY));
    run(6000);
    see("12%");
    assert(!shows("5-hour"));
    claude(0, NOW + 100, 0, 0, 12, IN(3 * DAY));
    run(6000);
    see("Not started yet");
    claude(0, NOW + 200, 90, (int)(NOW + s_now / 1000 + 50), 12, IN(3 * DAY));
    run(6000);
    see("90%");
    s_slow = true;
    run(100000);
    see("0%");
    assert(!shows("90%"));
    s_slow = false;
    s_into = NULL;
    muse_apps_post(GADGET_EV_DONE, 7, GADGET_ERR_FAILED);
    healthy();
    run(6000);

    /* Dim on USB. A Codex session that starts to wait lights the screen, chimes once and comes up. */
    assert(s_ambient && !s_chimes);
    screen(2);
    see("25%");
    s_working[1] = 2;
    healthy();
    while (s_ambient) run(10);
    assert(s_chimes == 3);
    screen(1);
    run(6000);
    see("Codex");
    see("Needs you");
    screen(0);
    assert(s_chimes == 3 && s_kept == 0);   /* the person's own choice stays */
    screen(1);
    s_working[1] = 0;
    healthy();
    run(6000);
    assert(!shows("Needs you"));
    press(400, 300, 160, 300);   /* it comes up from the computer's page too */
    see("Computer");
    s_working[1] = 2;
    healthy();
    run(6000);
    see("Codex");
    see("Needs you");
    s_working[1] = 0;
    healthy();
    run(6000);
    tap("Codex");
    s_usb = false;
    run(1000);
    assert(!s_ambient);
    s_battery = false;   /* none is fitted, so it runs on USB */
    run(1000);
    assert(s_ambient);
    screen(0);
    asked = s_asked;
    run(60000);
    assert(s_asked == asked);   /* dark: nothing runs */
    screen(1);
    run(2000);
    assert(s_asked > asked);
    press(120, 100, 120, 100);   /* the character */

    key(GADGET_BUTTON_SECONDARY);
    assert(s_exited);
    s_exited = false;
    swipe_back();
    assert(s_exited);
}

static void scene(const char *n)
{
    healthy();
    if (!strcmp(n, "clawdmeter-codex")) s_kept = 1;
    if (!strcmp(n, "clawdmeter-waits")) {
        s_working[0] = 2;
        healthy();
    }
    if (!strcmp(n, "clawdmeter-connect")) s_answer = GADGET_ERR_NOT_FOUND;
    if (!strcmp(n, "clawdmeter-unreachable") || !strcmp(n, "clawdmeter-computer-unreachable")) s_answer = GADGET_ERR_FAILED;
    if (!strcmp(n, "clawdmeter-old")) claude(0, AGO(1440), 25, IN(45 * 60), 40, IN(5 * DAY + 14 * HOUR));
    if (!strcmp(n, "clawdmeter-week")) claude(0, AGO(60), -1, 0, 12, IN(3 * DAY));
    if (!strcmp(n, "clawdmeter-new")) claude(0, AGO(60), 0, 0, 40, IN(5 * DAY + 14 * HOUR));
}

static void film(const char *path)
{
    static const struct { int working, used; } moods[] = {{0, 20}, {1, 20}, {1, 90}, {2, 20}, {1, 100}};
    char file[256];
    int n = 0;
    for (int account = 0; account < 2; account++) {
        for (size_t i = 0; i < sizeof(moods) / sizeof(moods[0]); i++) {
            s_working[0] = s_working[1] = moods[i].working;
            claude(0, NOW + 60, moods[i].used, IN(4 * HOUR), 1, IN(DAY));
            codex(0, NOW + 60, moods[i].used, IN(4 * HOUR), 1, IN(DAY));
            run(35000);
            for (int shot = 0; shot < 8; shot++, run(330)) {
                snprintf(file, sizeof(file), "%s-%03d.ppm", path, n++);
                view_draw(file);
            }
        }
        screen(2);
        for (int shot = 0; shot < 8; shot++, run(20000)) {
            snprintf(file, sizeof(file), "%s-%03d.ppm", path, n++);
            view_draw(file);
        }
        screen(1);
        key(GADGET_BUTTON_PRIMARY);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    bool flows = !strcmp(argv[1], "flow");
    if (flows) openings();
    if (!flows) scene(argv[1]);
    view_open();
    on_start();
    run(6000);
    if (!flows) {
        assert(argc == 3);
        if (!strcmp(argv[1], "clawdmeter-dim")) screen(2);
        if (!strncmp(argv[1], "clawdmeter-computer", 19)) {
            press(400, 300, 160, 300);
            press(400, 300, 160, 300);
        }
        if (!strcmp(argv[1], "film")) film(argv[2]);
        else view_answer(argv[2]);
        return 0;
    }
    flow();
    view_close();
    printf("ok\n");
    return 0;
}
