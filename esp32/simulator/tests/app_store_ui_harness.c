/* The charm's apps grid and App Store (muse_apps_grid.c, muse_apps_online_ui.c) on this LVGL, worked by a finger
 * like the charm's. The store's task, Wi-Fi and the app view are stand-ins. "flow" walks through the screens and what
 * each tap asks for; any other scene draws one screen to a PPM and answers >ui? on stdin (tools/amulet/test_ui.py). */
#undef NDEBUG
#include "charm_sim.h"

#include <time.h>

#include "src/draw/lv_draw_buf_private.h"
#include "muse_app_view.h"
#include "muse_apps_online.h"
#include "muse_apps_priv.h"
#include "muse_passcode.h"
#include "muse_settings.h"
#include "muse_state.h"

#define OLD "1111"
#define NEW "2222"

static lv_obj_t *s_root;

/* ---- What the screens stand on ---- */

bool muse_clock_local(struct tm *out) { *out = (struct tm){ .tm_hour = 9, .tm_min = 41 }; return true; }
bool muse_clock_24h(void) { return true; }
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_hidden(bar, true);
    (void)mid; (void)clock_w; (void)muted;
    return bar;
}

void muse_app_view_lock(void) {}
void muse_app_view_unlock(void) {}
lv_obj_t *muse_app_view_root(void) { return s_root; }
static muse_app_view_pull_fn s_pulls;
void muse_app_view_set_pull(muse_app_view_pull_fn fn) { s_pulls = fn; }
void muse_app_view_size(int *w, int *h, bool *round) { *w = *h = SIZE; *round = false; }

static float s_idle;
static bool s_closed;
static bool s_store_full;
static char s_went[40], s_opened[MUSE_APPS_ID_MAX];
void muse_state_poke(void) { s_idle = 0; }
float muse_state_idle_secs(void) { return s_idle; }
static bool s_custom_server;
bool charm_server_enabled(void) { return s_custom_server; }
void muse_apps_launcher_close(void) { s_closed = true; }
void muse_ui_open_settings(void) { strcpy(s_went, "settings"); }
void muse_settings_ui_open(const char *name) { strcpy(s_went, name); }
void muse_ui_goto(const char *page) { snprintf(s_went, sizeof(s_went), "%s", page); }
void muse_apps_running_id(char *out, size_t cap) { snprintf(out, cap, "clawdmeter"); }
void muse_settings_ui_ask_usage_server(const char *app) { snprintf(s_went + strlen(s_went), 20, " for %s", app); }
static char s_swipe_opens[2][MUSE_HOME_SWIPE_CAP];
void muse_settings_home_swipe(bool right, char out[MUSE_HOME_SWIPE_CAP]) { strcpy(out, s_swipe_opens[right]); }
void muse_settings_set_home_swipe(bool right, const char *id) { strcpy(s_swipe_opens[right], id); }
static const capability_t *s_usage;
bool capabilities_registry_register(const capability_t *dev) { s_usage = dev; return true; }

static struct { int type, a, b; } s_events[8];
static int s_event_count;
bool muse_apps_post(int type, int a, int b)
{
    assert(s_event_count < 8);
    s_events[s_event_count].type = type;
    s_events[s_event_count].a = a;
    s_events[s_event_count++].b = b;
    return true;
}

/* ---- The installed apps, and the store's requests ---- */

static muse_apps_entry_t s_installed[MUSE_APPS_MAX];
static int s_installed_count;
static unsigned s_revision_now;

static void installed(const char *id, const char *name, const char *icon, const char *color, const char *sha)
{
    muse_apps_entry_t *e = NULL;
    for (int i = 0; i < s_installed_count; i++) {
        if (!strcmp(s_installed[i].id, id)) e = &s_installed[i];
    }
    if (!e) e = &s_installed[s_installed_count++];
    memset(e, 0, sizeof(*e));
    strcpy(e->id, id);
    strcpy(e->name, name);
    strcpy(e->icon, icon);
    strcpy(e->color, color);
    strcpy(e->sha256, sha);
    s_revision_now++;
}

int muse_apps_store_list(muse_apps_entry_t *out, int max)
{
    assert(max >= s_installed_count);
    memcpy(out, s_installed, (size_t)s_installed_count * sizeof(*out));
    return s_installed_count;
}
unsigned muse_apps_store_revision(void) { return s_revision_now; }
bool muse_apps_store_find(const char *id, muse_apps_entry_t *out)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (!strcmp(s_installed[i].id, id)) {
            *out = s_installed[i];
            return true;
        }
    }
    return false;
}
bool muse_apps_store_open(const muse_apps_origin_t *o, const char *id)
{
    assert(o->from == MUSE_APPS_FROM_LAUNCHER);
    strcpy(s_opened, id);
    return !s_store_full;
}
bool muse_apps_store_remove(const muse_apps_origin_t *o, const char *id)
{
    (void)o;
    for (int i = 0; i < s_installed_count; i++) {
        if (!strcmp(s_installed[i].id, id)) {
            s_installed_count--;
            memmove(&s_installed[i], &s_installed[i + 1], (size_t)(s_installed_count - i) * sizeof(s_installed[0]));
            s_revision_now++;
            return true;
        }
    }
    return true;
}

static bool s_move_fails, s_moving;
static const char *s_failure;
static int s_moves;
bool muse_apps_store_moving(void) { return s_moving; }
const char *muse_apps_store_failure(void)
{
    const char *failure = s_move_fails ? "Couldn't save the new order" : s_failure;
    s_move_fails = false;
    s_failure = NULL;
    return failure;
}
bool muse_apps_store_move(const char *id, int to)
{
    assert(to >= 0 && to < s_installed_count);
    if (s_store_full) return false;
    s_moves++;
    s_revision_now++;
    if (s_move_fails) return true;
    int from = 0;
    while (strcmp(s_installed[from].id, id)) from++;
    muse_apps_entry_t app = s_installed[from];
    for (int step = to > from ? 1 : -1; from != to; from += step) s_installed[from] = s_installed[from + step];
    s_installed[to] = app;
    return true;
}

static const muse_apps_online_t LISTED[] = {
    {{"clawdmeter", "Clawdmeter", NEW, 4553, "chart", "orange", false}, "Preview Claude and Codex usage limits with sample data.", true},
    {{"pomodoro", "Pomodoro", NEW, 6281, "tomato", "red", false}, "Focus for 25 minutes, then take a break.", true},
    {{"weather", "Weather for the Next Seven Days", NEW, 48000, "cloud", "blue", false},
     "Hour by hour where you are, and what the week ahead will bring", true},
    {{"zen", "Zen", NEW, 900, "", "", false}, "Breathe.", false},
};
static bool s_asked, s_loaded;
static int s_opens, s_reloads, s_closes;
static char s_wanted[MUSE_APPS_ID_MAX];
static muse_apps_online_result_t s_result_now;
bool muse_apps_online_open(void)
{
    s_opens++;
    if (s_asked) return true;
    s_asked = true;
    s_loaded = false;
    return false;
}
void muse_apps_online_reload(void) { s_reloads++; s_asked = true; s_loaded = false; }
void muse_apps_online_install(const muse_apps_online_t *app) { s_asked = true; strcpy(s_wanted, app->app.id); }
bool muse_apps_online_busy(void) { return s_asked; }
muse_apps_online_result_t muse_apps_online_result(void) { assert(!s_asked); return s_result_now; }
const muse_apps_online_t *muse_apps_online_list(int *count)
{
    *count = s_loaded ? (int)(sizeof(LISTED) / sizeof(LISTED[0])) : 0;
    return s_loaded ? LISTED : NULL;
}
void muse_apps_online_close(void) { s_closes++; if (!s_asked) s_loaded = false; }

static bool s_guest;
static int s_blocked;   /* "Not Available", asked for */
bool muse_passcode_locked(void) { return false; }
bool muse_passcode_guest(void) { return s_guest; }
void muse_passcode_request_keypad(muse_pass_why_t why) { assert(why == MUSE_PASS_WHY_BLOCKED); s_blocked++; }

/* ---- Working it ---- */

static void run(int ms)
{
    for (; ms > 0; ms -= 10) {
        s_now += 10;
        lv_timer_handler();
        for (int i = 0; i < s_event_count; i++) {
            muse_apps_launcher_event(s_events[i].type, s_events[i].a, s_events[i].b);
        }
        s_event_count = 0;
        if (s_now % 250 == 0) muse_apps_launcher_frame(s_now);
    }
}

static void hold(const char *text)
{
    char selector[128];
    see(text);
    snprintf(selector, sizeof(selector), "text=%s", text);
    int x, y;
    assert(muse_ui_query_point(selector, &x, &y));
    s_finger = (lv_point_t){ x, y };
    s_down = true;
    run(600);
    s_down = false;
    run(600);
}

static void press_button(int button)
{
    muse_apps_post(MUSE_APP_EV_BUTTON, button, MUSE_APP_BTN_DOWN);
    muse_apps_post(MUSE_APP_EV_BUTTON, button, MUSE_APP_BTN_UP);
    run(600);
}

/* As the view passes them on. */
static void on_gesture(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) {
        muse_apps_post(MUSE_APP_EV_GESTURE, MUSE_APP_GESTURE_RIGHT, 0);
    }
}

static void swipe_back(void) { press(120, 240, 360, 240); }
static void scroll_down(void) { press(240, 420, 240, 120); }

/* The request that runs ends. */
static void answer(muse_apps_online_result_t result)
{
    assert(s_asked);
    s_result_now = result;
    if (!s_wanted[0]) {
        s_loaded = result == MUSE_APPS_ONLINE_OK;
    } else if (result == MUSE_APPS_ONLINE_OK) {
        for (size_t i = 0; i < sizeof(LISTED) / sizeof(LISTED[0]); i++) {
            const muse_apps_entry_t *e = &LISTED[i].app;
            if (!strcmp(e->id, s_wanted)) installed(e->id, e->name, e->icon, e->color, e->sha256);
        }
    }
    s_wanted[0] = '\0';
    s_asked = false;
    run(300);
}

/* The grid, the first thing on the screen over the view's root. */
static lv_obj_t *apps_grid(void) { return lv_obj_get_child(lv_obj_get_child(muse_app_view_root(), 0), 0); }

/* The app that was opened goes: back to where it was opened, or Home and Apps again later. */
static void app_closes(bool back)
{
    lv_obj_clean(muse_app_view_root());
    muse_apps_launcher_show(back);
    run(600);
}

static void open_store(void)
{
    tap("App Store");
}

static void nine_apps(void)
{
    installed("timer", "Timer", "clock", "yellow", OLD);
    installed("stopwatch", "Stopwatch", "timer", "mint", OLD);
    installed("music", "Music", "music", "pink", OLD);
    installed("clawdmeter", "Clawdmeter", "chart", "orange", OLD);
    installed("calculator", "Calculator", "calculator", "indigo", OLD);
    installed("sampler", "Sampler", "pads", "purple", OLD);
}

static bool order_is(const char *ids)
{
    char got[MUSE_APPS_MAX * (MUSE_APPS_ID_MAX + 1)] = "";
    for (int i = 0; i < s_installed_count; i++) {
        strcat(got, i ? " " : "");
        strcat(got, s_installed[i].id);
    }
    return !strcmp(got, ids);
}

/* Where a cell shows: column and row, from 0. */
static void at(const char *text, int column, int row)
{
    char selector[128];
    int x, y;
    see(text);
    snprintf(selector, sizeof(selector), "text=%s", text);
    assert(muse_ui_query_point(selector, &x, &y));
    if ((x - 33) / 138 != column || (y - 66) / 138 != row) {
        fprintf(stderr, "%s is at %d,%d\n", text, x, y);
        abort();
    }
}

#define LEFT "Home Swipe Left"
#define RIGHT "Home Swipe Right"

/* The options of a held app, and the owner's order. */
static void options(void)
{
    hold("Pomodoro");
    scroll_down();
    see("Remove");
    assert(!s_pulls(true) && !s_pulls(false));
    assert(!shows("Move") && !s_opened[0]);   /* the only app has nowhere to go */
    swipe_back();
    nine_apps();
    run(300);
    at("Pomodoro", 0, 0);
    at("App Store", 2, 2);

    /* What a swipe on Home opens: one thing a side, an app or one of the charm's own screens. */
    hold("Timer");
    tap(LEFT);
    scroll_down();
    tap(RIGHT);
    assert(!strcmp(s_swipe_opens[0], "timer") && !strcmp(s_swipe_opens[1], "timer"));
    swipe_back();
    scroll_down();
    hold("Settings");
    assert(!shows("Move") && !shows("Remove"));
    tap(LEFT);
    assert(!strcmp(s_swipe_opens[0], MUSE_SCREEN_SETTINGS) && !strcmp(s_swipe_opens[1], "timer"));
    swipe_back();
    press(240, 120, 240, 420);
    hold("Timer");
    tap(LEFT);    /* off since Settings took it, so on again */
    tap(LEFT);
    assert(!s_swipe_opens[0][0] && !strcmp(s_swipe_opens[1], "timer"));
    swipe_back();
    assert(!s_opened[0]);

    hold("Timer");
    tap("Move");
    see("Move Timer");
    tap("Timer");
    tap("Activity");
    see("Move Timer");
    assert(!s_moves);
    tap("Clawdmeter");
    assert(s_moves == 1 && order_is("pomodoro stopwatch music clawdmeter timer calculator sampler"));
    assert(!shows("Move Timer"));
    at("Stopwatch", 1, 0);
    at("Timer", 1, 1);
    hold("Timer");
    tap("Move");
    tap("Pomodoro");
    assert(order_is("timer pomodoro stopwatch music clawdmeter calculator sampler"));
    at("Timer", 0, 0);

    /* Left without moving: the button, then a swipe. Each only goes one step back. */
    hold("Music");
    tap("Move");
    press_button(MUSE_APP_BUTTON_SECONDARY);
    assert(!shows("Move Music") && !s_closed);
    hold("Music");
    swipe_back();
    assert(!shows("Move") && !s_closed && s_moves == 2);

    /* Too busy, then not saved. */
    hold("Music");
    tap("Move");
    s_store_full = true;
    tap("Timer");
    see("Busy. Try again.");
    see("Move Music");
    s_store_full = false;
    s_move_fails = true;
    s_moving = true;   /* the store is busy with something else, which changes its revision */
    tap("Timer");
    at("Music", 0, 0);
    s_moving = false;
    run(300);
    see("Couldn't save the new order");
    at("Timer", 0, 0);

    /* Taps the grid can't have meant: no such cell, or one from before the apps changed places. */
    s_opened[0] = '\0';
    muse_apps_post(100, -1, 0);
    muse_apps_post(100, 0, -1);
    run(300);
    assert(!s_opened[0]);

    /* Other apps come and go meanwhile, then the held one goes. */
    hold("Music");
    tap("Move");
    muse_apps_store_remove(NULL, "timer");
    run(300);
    see("Move Music");
    muse_apps_store_remove(NULL, "music");
    run(300);
    assert(!shows("Move Music") && !shows("Music"));
    hold("Sampler");
    muse_apps_store_remove(NULL, "sampler");
    run(300);
    see("App Store");

    /* Removed, after the question. Cancel goes back to the options. */
    hold("Calculator");
    scroll_down();
    tap("Remove");
    see("Remove App?");
    tap("Cancel");
    see("Move");
    int ask = 2;
    muse_apps_post(MUSE_APPS_EV_ANSWER, ask, 0);   /* a double tap only asks */
    muse_apps_post(MUSE_APPS_EV_ANSWER, ask, 0);
    run(600);
    see("Remove App?");
    tap("Remove");
    see("Removing Calculator...");
    assert(order_is("pomodoro stopwatch clawdmeter"));
    muse_apps_store_remove(NULL, "stopwatch");
    muse_apps_store_remove(NULL, "clawdmeter");
    run(300);
    at("Activity", 1, 0);
}

static void *no_memory(size_t size, lv_color_format_t format)
{
    (void)size, (void)format;
    return NULL;
}

/* The cells are drawn into a picture, which must not outlive what it shows. */
static void grid_picture(void)
{
    /* Fewer rows while it's scrolled to the end: it stops at the new end. */
    scroll_down();
    int end = lv_obj_get_scroll_y(apps_grid());
    for (char id[2] = "a"; id[0] <= 'c'; id[0]++) muse_apps_store_remove(NULL, id);
    run(300);
    assert(lv_obj_get_scroll_y(apps_grid()) < end && lv_obj_get_scroll_bottom(apps_grid()) == 0);

    /* The apps change under a finger: its highlight goes, and doesn't stay in the picture. Its lift opens nothing. */
    s_opened[0] = '\0';
    s_finger = (lv_point_t){ 100, 150 };
    s_down = true;
    run(100);
    installed("a", "a", "", "", OLD);
    run(300);
    for (uint32_t i = 0; i < lv_obj_get_child_count(apps_grid()); i++) {
        assert(!lv_obj_has_state(lv_obj_get_child(apps_grid(), i), LV_STATE_PRESSED));
    }
    s_down = false;
    run(300);
    assert(!s_opened[0]);

    /* Without memory for one, after a grid that had it: the cells show themselves. */
    lv_obj_clean(muse_app_view_root());
    lv_draw_buf_handlers_t *memory = lv_draw_buf_get_handlers();
    lv_draw_buf_malloc_cb_t get = memory->buf_malloc_cb;
    memory->buf_malloc_cb = no_memory;
    muse_apps_launcher_show(false);
    run(600);
    memory->buf_malloc_cb = get;
    lv_obj_t *first = lv_obj_get_child(apps_grid(), 0);
    assert(lv_obj_check_type(first, &lv_label_class) && lv_obj_get_style_opa_layered(first, 0) == LV_OPA_COVER);
    lv_obj_clean(muse_app_view_root());
    muse_apps_launcher_show(false);
    run(600);
}

/* The store with every app of its list installed, in an old version. */
static void open_outdated_store(void)
{
    s_installed_count = 0;
    for (size_t i = 0; i < sizeof(LISTED) / sizeof(LISTED[0]); i++) {
        const muse_apps_entry_t *e = &LISTED[i].app;
        installed(e->id, e->name, e->icon, e->color, OLD);
    }
    run(300);
    open_store();
    answer(MUSE_APPS_ONLINE_OK);
}

static void update_all(void)
{
    /* One app fails and the others go on. What needs newer firmware is left out. */
    open_outdated_store();
    tap("Update All");
    assert(!strcmp(s_wanted, "clawdmeter"));
    see("Updating 1 of 3...");
    s_idle = 29;
    answer(MUSE_APPS_ONLINE_DAMAGED);
    assert(s_idle == 0);
    assert(!strcmp(s_wanted, "pomodoro"));
    see("Updating 2 of 3...");
    see("Couldn't update");
    tap("Updating 2 of 3...");
    tap("Clawdmeter");
    tap("Update");   /* one download at a time */
    assert(!strcmp(s_wanted, "pomodoro"));
    answer(MUSE_APPS_ONLINE_OK);   /* goes on from any page */
    assert(!strcmp(s_wanted, "weather"));
    swipe_back();
    see("Updating 3 of 3...");
    answer(MUSE_APPS_ONLINE_OK);
    assert(!s_asked);
    see("Update All");
    tap("Clawdmeter");   /* why, although others came after it */
    see("The download was damaged, so nothing was installed.");
    see("Try Again");
    swipe_back();
    see("Couldn't update");
    tap("Update All");
    see("Updating 1 of 1...");
    answer(MUSE_APPS_ONLINE_OK);
    assert(!s_asked && !shows("Update All") && !shows("Couldn't update"));
    swipe_back();

    /* Without Wi-Fi the others would fail too. */
    open_outdated_store();
    tap("Update All");
    answer(MUSE_APPS_ONLINE_NO_WIFI);
    assert(!s_asked);
    see("Your charm isn't connected to Wi-Fi. Connect to update your apps.");
    s_went[0] = '\0';
    tap("Wi-Fi Settings");
    assert(!strcmp(s_went, "settings/wifi"));
    tap("Update All");
    assert(!strcmp(s_wanted, "clawdmeter") && !shows("Couldn't update"));

    /* Left halfway: the app in hand is finished, and no other starts. */
    swipe_back();
    answer(MUSE_APPS_ONLINE_OK);
    assert(!s_asked);
    open_store();
    answer(MUSE_APPS_ONLINE_OK);
    assert(!s_asked && !shows("Updating 2 of 3..."));
    see("Update All");
    swipe_back();
}

static void flow(void)
{
    options();
    see("Pomodoro");
    see("Activity");
    press_button(MUSE_APP_BUTTON_PRIMARY);   /* rows take touch */
    press_button(MUSE_APP_BUTTON_PRIMARY);
    assert(!s_opened[0] && !s_closed);
    press_button(MUSE_APP_BUTTON_SECONDARY);
    assert(s_closed);
    s_closed = false;

    /* No Wi-Fi, then a server that can't be reached, then the list. */
    open_store();
    see("Getting apps...");
    assert(s_opens == 1);
    answer(MUSE_APPS_ONLINE_NO_WIFI);
    see("Your charm isn't connected to Wi-Fi. Connect to see the apps.");
    tap("Wi-Fi Settings");
    assert(!s_closed && !strcmp(s_went, "settings/wifi"));   /* over the store, which back returns to */
    swipe_back();
    see("Activity");
    assert(s_closes == 1);
    open_store();
    s_custom_server = true;
    answer(MUSE_APPS_ONLINE_NO_ANSWER);
    see("Your custom server isn't answering. Check that it's running and that this Wi-Fi can reach it.");
    s_custom_server = false;
    tap("Try Again");
    assert(s_reloads == 1);
    answer(MUSE_APPS_ONLINE_OK);
    see("Update available");

    /* An install, looked at from the list while it runs. */
    tap("Clawdmeter");
    see("5 KB");
    tap("Install");
    assert(!strcmp(s_wanted, "clawdmeter"));
    see("Installing...");
    s_idle = 29;
    run(1000);
    assert(s_idle == 0);   /* a download keeps the screen on */
    swipe_back();
    see("App Store");
    see("Installing...");
    tap("Pomodoro");
    tap("Update");   /* one download at a time */
    assert(!strcmp(s_wanted, "clawdmeter"));
    swipe_back();
    answer(MUSE_APPS_ONLINE_OK);
    see("Installed");

    /* An update that fails, then works, and the app opened. */
    tap("Pomodoro");
    tap("Update");
    see("Updating...");
    answer(MUSE_APPS_ONLINE_INTERRUPTED);
    see("The download stopped partway. Check your Wi-Fi connection.");
    assert(!shows("Focus for 25 minutes, then take a break."));   /* in its place, so the button stays in view */
    tap("Try Again");
    answer(MUSE_APPS_ONLINE_DAMAGED);
    see("The download was damaged, so nothing was installed.");
    tap("Try Again");
    answer(MUSE_APPS_ONLINE_OK);
    see("Updated");
    s_store_full = true;
    tap("Open");
    see("Busy. Try again.");
    s_store_full = false;
    tap("Open");
    assert(!strcmp(s_opened, "pomodoro"));
    muse_apps_launcher_open_failed("This app couldn't open. Try again, or restart.");
    run(300);
    see("This app couldn't open. Try again, or restart.");
    s_failure = "Couldn't remove the app. Try again.";
    run(300);
    see("Couldn't remove the app. Try again.");

    /* Closed, that app gives way to its page; closed with Home, it doesn't when Apps opens the next time. */
    tap("Open");
    app_closes(true);
    see("Getting apps...");
    answer(MUSE_APPS_ONLINE_OK);
    see("Open");
    assert(!shows("App Store") && shows("Pomodoro"));
    swipe_back();
    see("App Store");
    swipe_back();
    see("Activity");
    open_store();
    answer(MUSE_APPS_ONLINE_OK);
    tap("Pomodoro");
    tap("Open");
    app_closes(true);
    muse_apps_launcher_note("Connect to Wi-Fi to get the game.");   /* as show_launcher() does, before the list is back */
    answer(MUSE_APPS_ONLINE_OK);
    see("Connect to Wi-Fi to get the game.");
    tap("Open");
    app_closes(false);
    see("Activity");
    open_store();
    answer(MUSE_APPS_ONLINE_OK);
    see("App Store");
    tap("Pomodoro");

    /* Removed only after the question. */
    scroll_down();
    tap("Remove");
    see("Remove App?");
    tap("Cancel");
    assert(s_installed_count == 2);
    scroll_down();
    tap("Remove");
    tap("Remove");
    assert(s_installed_count == 1);
    see("Install");
    swipe_back();
    see("App Store");

    /* An app this firmware can't run. */
    scroll_down();
    tap("Zen");
    see("Needs newer charm software.");
    assert(!shows("Install"));
    s_went[0] = '\0';
    tap("Update Charm");
    assert(!strcmp(s_went, "settings/update"));
    swipe_back();

    /* The list changed since it was loaded. */
    tap("Pomodoro");
    tap("Install");
    answer(MUSE_APPS_ONLINE_CHANGED);
    see("There's a newer version of this app. Refresh to get it.");
    tap("Refresh");
    see("Getting apps...");
    assert(s_reloads == 2);
    answer(MUSE_APPS_ONLINE_OK);

    /* An install that fails while its page isn't shown still says so there. */
    tap("Pomodoro");
    tap("Install");
    swipe_back();
    answer(MUSE_APPS_ONLINE_NO_SPACE);
    tap("Pomodoro");
    see("There's no room for this app. Remove one you don't use first.");

    /* Left and opened again while an install runs: it's still shown, and the apps already here wait for it. */
    tap("Try Again");
    swipe_back();
    swipe_back();
    open_store();
    see("Installing...");
    tap("Clawdmeter");
    s_opened[0] = '\0';
    tap("Open");
    assert(!s_opened[0]);
    press_button(MUSE_APP_BUTTON_SECONDARY);   /* back, as a swipe */
    see("App Store");
    answer(MUSE_APPS_ONLINE_FAILED);
    tap("Pomodoro");
    see("This app couldn't be installed. Try again later.");
    swipe_back();

    /* Back to Apps, which has what was installed. */
    swipe_back();
    see("Activity");
    see("Clawdmeter");
    assert(!shows("Pomodoro") && s_closes == 7);
    tap("Activity");
    assert(!s_closed && !strcmp(s_went, "activity"));
    tap("Settings");
    assert(!s_closed && !strcmp(s_went, "settings"));

    /* Back from what it opened, the grid is where it was, on whole rows; opened afresh, at its top. */
    nine_apps();
    for (char id[2] = "a"; id[0] <= 'c'; id[0]++) installed(id, id, "", "", OLD);
    run(300);
    scroll_down();
    int scrolled = lv_obj_get_scroll_y(apps_grid());
    assert(scrolled > 0 && scrolled % 138 == 0);
    press(240, 10, 240, 360);   /* the system's swipe for Quick Settings: not the grid's */
    assert(lv_obj_get_scroll_y(apps_grid()) == scrolled);
    assert(!s_pulls(true));         /* scrolled, a pull down doesn't close it */
    press(20, 200, 20, 440);    /* a drag beside the cells is */
    assert(lv_obj_get_scroll_y(apps_grid()) == 0);
    run(400);
    assert(s_pulls(true));          /* at its top, at rest, it does; just come there, not yet */
    scroll_down();
    lv_obj_scroll_to_y(apps_grid(), 0, LV_ANIM_OFF);
    assert(!s_pulls(true) && s_pulls(false));
    run(400);
    assert(s_pulls(true));
    scroll_down();
    assert(lv_obj_get_scroll_y(apps_grid()) == scrolled);
    open_store();
    swipe_back();
    see("Activity");
    assert(lv_obj_get_scroll_y(apps_grid()) == scrolled);
    tap("Sampler");
    assert(!strcmp(s_opened, "sampler"));
    app_closes(true);
    assert(lv_obj_get_scroll_y(apps_grid()) == scrolled);
    lv_obj_clean(muse_app_view_root());
    muse_apps_launcher_show(false);
    assert(lv_obj_get_scroll_y(apps_grid()) == 0);
    grid_picture();
    update_all();

    /* Clawdmeter asks for its computer: the keyboard is up before the app goes. */
    s_closed = false;
    muse_apps_online_ui_init();
    assert(!strcmp(s_usage->name, "usage") && s_usage->n_actions == 1);
    assert(!s_usage->call(s_usage, 0, NULL, 0, NULL));
    assert(s_closed && !strcmp(s_went, "settings for clawdmeter"));
}

/* A swipe on Home opens the App Store, and going back from it leads there, also after an app opened from it. */
static void store_from_home(void)
{
    s_installed_count = 0;
    installed("pomodoro", "Pomodoro", "tomato", "red", NEW);
    s_closed = false;
    lv_obj_clean(muse_app_view_root());
    muse_apps_online_ui_from_home(true, true);
    muse_apps_launcher_show(false);
    answer(MUSE_APPS_ONLINE_OK);
    see("App Store");
    tap("Pomodoro");
    tap("Open");
    app_closes(true);
    answer(MUSE_APPS_ONLINE_OK);
    swipe_back();
    see("App Store");
    assert(!s_closed);
    swipe_back();
    assert(s_closed);
    s_closed = false;
    lv_obj_clean(muse_app_view_root());
    muse_apps_online_ui_from_home(false, false);
    muse_apps_launcher_show(false);
    run(600);
    open_store();
    answer(MUSE_APPS_ONLINE_OK);
    swipe_back();
    see("Activity");
    assert(!s_closed);
}

/* A guest opens apps and looks around the App Store, and changes nothing. */
static void guest(void)
{
    s_installed_count = 0;
    nine_apps();
    lv_obj_clean(muse_app_view_root());
    muse_apps_launcher_show(false);
    run(600);
    char before[256] = "timer stopwatch music clawdmeter calculator sampler";
    assert(order_is(before));
    hold("Calculator");
    scroll_down();
    tap("Remove");
    see("Remove App?");   /* left open before it's handed over */
    s_guest = true;
    tap("Remove");
    assert(s_blocked == 1 && order_is(before));
    tap("Cancel");
    see("Move");
    assert(s_blocked == 1);
    tap(LEFT);
    assert(s_blocked == 2 && !s_swipe_opens[0][0]);
    s_blocked--;
    tap("Move");
    scroll_down();
    tap("Remove");
    assert(s_blocked == 3 && order_is(before) && !shows("Move Calculator") && !shows("Remove App?"));
    swipe_back();
    tap("Sampler");
    assert(!strcmp(s_opened, "sampler") && s_blocked == 3);
    app_closes(true);
    s_guest = false;
    hold("Calculator");
    tap("Move");
    s_guest = true;
    tap("Timer");   /* its new place */
    assert(s_blocked == 4 && order_is(before));
    swipe_back();
    s_guest = false;
    open_outdated_store();
    s_guest = true;
    s_wanted[0] = '\0';
    tap("Update All");
    assert(s_blocked == 5 && !s_asked);
    tap("Pomodoro");
    tap("Update");
    assert(s_blocked == 6 && !s_asked && !s_wanted[0]);
    if (!shows("Remove")) scroll_down();
    tap("Remove");
    int count = s_installed_count;
    tap("Remove");
    assert(s_blocked == 7 && s_installed_count == count);
    s_went[0] = '\0';
    s_usage->call(s_usage, 0, NULL, 0, NULL);
    assert(s_blocked == 8 && !s_went[0]);
    s_guest = false;
}

static void scene(const char *name)
{
    if (!strncmp(name, "apps", 4)) {
        nine_apps();
        if (!strcmp(name, "apps-many")) {
            installed("weather", "Weather for the Next Seven Days", "cloud", "blue", OLD);
            installed("notes", "Notes", "", "", OLD);
        }
        run(300);
        if (!strcmp(name, "apps-many")) {
            scroll_down();   /* from a cut name */
            assert(lv_obj_get_scroll_y(apps_grid()) == 138);
        }
        if (!strcmp(name, "apps-options") || !strcmp(name, "apps-move")) hold("Sampler");
        if (!strcmp(name, "apps-move")) tap("Move");
        if (!strcmp(name, "apps-options-settings")) {
            muse_settings_set_home_swipe(true, MUSE_SCREEN_SETTINGS);
            scroll_down();
            hold("Settings");
        }
        return;
    }
    if (!strcmp(name, "store-updating-all") || !strcmp(name, "store-update-stopped")) {
        open_outdated_store();
        tap("Update All");
        answer(MUSE_APPS_ONLINE_DAMAGED);
        if (!strcmp(name, "store-update-stopped")) answer(MUSE_APPS_ONLINE_NO_WIFI);
        return;
    }
    open_store();
    answer(!strcmp(name, "store-offline")       ? MUSE_APPS_ONLINE_NO_WIFI
           : !strcmp(name, "store-unreachable") ? MUSE_APPS_ONLINE_NO_ANSWER
                                                : MUSE_APPS_ONLINE_OK);
    static const struct { const char *scene, *app, *button; bool fails; } PAGES[] = {
        { "store-install", "Clawdmeter", NULL, false },     { "store-installing", "Clawdmeter", "Install", false },
        { "store-failed", "Clawdmeter", "Install", true },  { "store-update", "Pomodoro", NULL, false },
        { "store-long", "Weather for the N...", NULL, false },  { "store-newer", "Zen", NULL, false },
        { "store-remove", "Pomodoro", "Remove", false },
    };
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]); i++) {
        if (strcmp(name, PAGES[i].scene)) continue;
        if (!shows(PAGES[i].app)) scroll_down();
        tap(PAGES[i].app);
        if (PAGES[i].button) {
            if (!shows(PAGES[i].button)) scroll_down();
            tap(PAGES[i].button);
            if (PAGES[i].fails) answer(MUSE_APPS_ONLINE_DAMAGED);
        }
        return;
    }
    assert(!strcmp(name, "store") || !strcmp(name, "store-offline") || !strcmp(name, "store-unreachable"));
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    glass_on();
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, SIZE, SIZE);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_root, on_gesture, LV_EVENT_GESTURE, NULL);

    installed("pomodoro", "Pomodoro", "tomato", "red", OLD);
    assert(muse_apps_launcher_show(false));
    run(600);
    if (!strcmp(argv[1], "flow")) {
        flow();
        store_from_home();
        guest();
        printf("ok\n");
    } else {
        assert(argc == 3);
        scene(argv[1]);
        run(600);
        view_answer(argv[2]);
    }
    lv_obj_delete(s_root);
    lv_deinit();
    return 0;
}
