/*
 * The App Store's screens, on the apps list's view: the list, an app's page,
 * and the question before removing one. Wear's list, buttons and text
 * (muse_charm_ui.h). One page exists at a time, built from what
 * muse_apps_online.c and the store have, and again when a request ends or the
 * installed apps change.
 *
 * LVGL's callbacks only post to the app task (muse_apps_post); the rest runs
 * there, under LVGL's lock.
 */

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "lvgl.h"
#include "muse_app_view.h"
#include "muse_charm_update.h"
#include "muse_apps_online.h"
#include "muse_apps.h"
#include "muse_apps_priv.h"
#include "muse_charm_ui.h"
#include "muse_passcode.h"
#include "muse_settings_ui.h"
#include "muse_state.h"
#include "muse_text.h"
#include "muse_ui.h"

/* What a tap asks for: an app of the list from 0, or one of these. */
enum { INSTALL = -1, OPEN = -2, REMOVE = -3, RELOAD = -4, WIFI = -5, SYSTEM = -6, UPDATE_ALL = -7 };

#define NO_APP (-1)
#define APP_DISC 40       /* on its page, in dp */

typedef enum { PAGE_LIST, PAGE_APP, PAGE_ASK } page_t;

static const muse_apps_origin_t s_origin = {.from = MUSE_APPS_FROM_LAUNCHER};

static lv_obj_t *s_screen;    /* NULL while the App Store is closed */
static page_t s_page;
static int s_app;             /* PAGE_APP's and PAGE_ASK's, in the list */
static int s_scroll;          /* the list's, for coming back to it */
static bool s_busy;           /* as the page shows it */
static int s_installing;      /* the app being installed, or just tried, in the list; NO_APP: the list loads */
static bool s_updating;       /* that install replaces an app */
static int s_next = NO_APP;   /* Update All: where in the list it goes on; NO_APP: it doesn't run */
static int s_nth, s_updates;  /* it's at the nth of so many */
static EXT_RAM_BSS_ATTR uint8_t s_results[MUSE_APPS_MAX];   /* how it went for each app of the list, a muse_apps_online_result_t */
static EXT_RAM_BSS_ATTR char s_failed[120];   /* why this page's app didn't open, or stopped */
static EXT_RAM_BSS_ATTR char s_opened[MUSE_APPS_ID_MAX];   /* the app opened from its page, for coming back to that */
static bool s_from_home;      /* back leads there, not to the grid */
static bool s_from_left;      /* and it slides in from there */
static unsigned s_revision;   /* of the installed apps, as the page shows them */

static void on_tap(lv_event_t *e)
{
    muse_apps_post(MUSE_APPS_EV_ONLINE, (int)(intptr_t)lv_event_get_user_data(e), 0);
}

static void on_deleted(lv_event_t *e)
{
    (void)e;
    s_screen = NULL;
    s_next = NO_APP;
    muse_apps_online_close();
}

static lv_obj_t *text(lv_obj_t *parent, muse_charm_text_t type, uint32_t color, const char *utf8)
{
    char shown[MUSE_APPS_DESCRIPTION_MAX];
    snprintf(shown, sizeof(shown), "%s", utf8);
    muse_text_to_ascii(shown, sizeof(shown));
    lv_obj_t *l = muse_charm_label(parent, type, color, shown);
    lv_obj_set_width(l, lv_pct(100));
    return l;
}

static void note(lv_obj_t *list, muse_charm_text_t type, uint32_t color, const char *utf8)
{
    lv_obj_set_style_text_align(text(list, type, color, utf8), LV_TEXT_ALIGN_CENTER, 0);
}

static void tappable(lv_obj_t *button, int what)
{
    lv_obj_set_event_bubble(button, true);   /* its presses reach the list's swipe */
    lv_obj_add_event_cb(button, on_tap, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)what);
}

static lv_obj_t *action(lv_obj_t *list, const char *icon, const char *label, uint32_t color, int what)
{
    lv_obj_t *b = muse_charm_text_button(list, icon, label, color);
    tappable(b, what);
    return b;
}

/* The page's one main action, filled, under its text. */
static lv_obj_t *main_action(lv_obj_t *list, const char *icon, const char *label, int what)
{
    lv_obj_t *b = action(list, icon, label, MUSE_CHARM_ON_SURFACE, what);
    muse_charm_main_button(b, true);
    if (lv_obj_get_index(b) > 1) muse_charm_group(b);   /* the header has its own space under it */
    return b;
}

/* ---- What went wrong ---- */

_Static_assert(MUSE_APPS_MAX == 24, "problem() says how many apps fit");

/* What happened, then what to do about it. */
static const char *problem(muse_apps_online_result_t result, bool app)
{
    switch (result) {
    case MUSE_APPS_ONLINE_OK: return NULL;
    case MUSE_APPS_ONLINE_NO_WIFI:
        return app ? "Your charm isn't connected to Wi-Fi. Connect to get this app."
                   : "Your charm isn't connected to Wi-Fi. Connect to see the apps.";
    case MUSE_APPS_ONLINE_NO_ANSWER:
        return charm_server_enabled()
                   ? "Your custom server isn't answering. Check that it's running and that this Wi-Fi can reach it."
                   : "The App Store isn't answering. Check that your Wi-Fi has internet.";
    case MUSE_APPS_ONLINE_UNAVAILABLE: return "The App Store isn't working right now. Try again later.";
    case MUSE_APPS_ONLINE_INTERRUPTED: return "The download stopped partway. Check your Wi-Fi connection.";
    case MUSE_APPS_ONLINE_DAMAGED: return "The download was damaged, so nothing was installed.";
    case MUSE_APPS_ONLINE_CHANGED: return "There's a newer version of this app. Refresh to get it.";
    case MUSE_APPS_ONLINE_BUSY: return "Your charm is busy. Try again.";
    case MUSE_APPS_ONLINE_NO_SPACE: return "There's no room for this app. Remove one you don't use first.";
    case MUSE_APPS_ONLINE_TOO_MANY:
        return "Your charm is full, with 24 apps. Remove one you don't use first.";
    case MUSE_APPS_ONLINE_NOT_SAVED: return "Your charm couldn't save this app. Restarting the charm may help.";
    case MUSE_APPS_ONLINE_FAILED: break;
    }
    return "This app couldn't be installed. Try again later.";
}

/* ---- The list ---- */

static void one_line(lv_obj_t *label)
{
    lv_obj_set_height(label, lv_font_get_line_height(lv_obj_get_style_text_font(label, 0)));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
}

static const char *install_label(void)
{
    return s_updating ? "Updating..." : "Installing...";
}

static bool can_update(const muse_apps_online_t *o)
{
    muse_apps_entry_t mine;
    return o->supported && muse_apps_store_find(o->app.id, &mine) && strcmp(mine.sha256, o->app.sha256);
}

static int count_updates(const muse_apps_online_t *apps, int count)
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        n += can_update(&apps[i]);
    }
    return n;
}

static void app_row(lv_obj_t *list, const muse_apps_online_t *o, int i)
{
    lv_obj_t *b = muse_charm_button(list, MUSE_CHARM_ICON_LARGE);
    tappable(b, i);
    muse_apps_disc(b, muse_charm_px(MUSE_CHARM_ICON_LARGE), &o->app);
    lv_obj_t *labels = lv_obj_create(b);
    lv_obj_remove_style_all(labels);
    lv_obj_remove_flag(labels, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_height(labels, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(labels, 1);
    lv_obj_set_flex_flow(labels, LV_FLEX_FLOW_COLUMN);
    muse_apps_entry_t installed;
    const char *state = s_busy && i == s_installing                    ? install_label()
                        : !muse_apps_store_find(o->app.id, &installed) ? o->description
                        : !strcmp(installed.sha256, o->app.sha256)     ? "Installed"
                        : s_results[i]                                 ? "Couldn't update"
                                                                       : "Update available";
    one_line(text(labels, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, o->app.name));
    one_line(text(labels, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, state));
}

/* Without a network the other apps would fail too. */
static bool offline(muse_apps_online_result_t result)
{
    return result == MUSE_APPS_ONLINE_NO_WIFI || result == MUSE_APPS_ONLINE_NO_ANSWER;
}

static void build_update_all(lv_obj_t *list, const muse_apps_online_t *apps, int count)
{
    char label[32] = "Update All";
    bool running = s_next != NO_APP;
    if (!running && !count_updates(apps, count)) {
        return;
    }
    if (running) {
        snprintf(label, sizeof(label), "Updating %d of %d...", s_nth, s_updates);
    } else if (s_installing != NO_APP && offline(s_results[s_installing])) {   /* it stopped there */
        bool wifi = s_results[s_installing] == MUSE_APPS_ONLINE_NO_WIFI;
        note(list, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE,
             wifi ? "Your charm isn't connected to Wi-Fi. Connect to update your apps." : problem(MUSE_APPS_ONLINE_NO_ANSWER, true));
        if (wifi) {
            main_action(list, MUSE_CHARM_ICON_WIFI, "Wi-Fi Settings", WIFI);
            action(list, MUSE_CHARM_ICON_DOWNLOAD, label, MUSE_CHARM_ON_SURFACE, UPDATE_ALL);
            return;
        }
    }
    muse_charm_button_enable(main_action(list, running ? NULL : MUSE_CHARM_ICON_DOWNLOAD, label, UPDATE_ALL), !s_busy);
}

static void build_list(lv_obj_t *list)
{
    muse_charm_header(list, "App Store");
    if (s_busy && s_installing == NO_APP) {
        note(list, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE_VARIANT, "Getting apps...");
        return;
    }
    int count;
    const muse_apps_online_t *apps = muse_apps_online_list(&count);
    build_update_all(list, apps, count);
    uint32_t first = lv_obj_get_child_count(list);
    for (int i = 0; i < count; i++) {
        app_row(list, &apps[i], i);
    }
    if (count && first > 1) muse_charm_group(lv_obj_get_child(list, first));
    if (apps) {
        return;
    }
    note(list, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, problem(muse_apps_online_result(), false));
    if (muse_apps_online_result() == MUSE_APPS_ONLINE_NO_WIFI) {
        main_action(list, MUSE_CHARM_ICON_WIFI, "Wi-Fi Settings", WIFI);
    } else {
        main_action(list, MUSE_CHARM_ICON_REFRESH, "Try Again", RELOAD);
    }
}

/* ---- An app's page ---- */

static void build_app(lv_obj_t *list, const muse_apps_online_t *o)
{
    muse_apps_entry_t mine;
    bool installed = muse_apps_store_find(o->app.id, &mine);
    bool update = installed && strcmp(mine.sha256, o->app.sha256);
    char name[MUSE_APPS_NAME_MAX], size[16];
    snprintf(name, sizeof(name), "%s", o->app.name);
    muse_text_to_ascii(name, sizeof(name));
    muse_charm_header(list, name);
    muse_apps_disc(list, muse_charm_px(APP_DISC), &o->app);
    bool tried = s_app == s_installing, needs_charm = !o->supported && (update || !installed);
    muse_apps_online_result_t result = s_busy   ? MUSE_APPS_ONLINE_OK
                                       : tried  ? muse_apps_online_result()
                                       : update ? s_results[s_app]
                                                : MUSE_APPS_ONLINE_OK;
    const char *wrong = s_failed[0] ? s_failed : problem(result, true);
    note(list, MUSE_CHARM_LABEL, MUSE_CHARM_ON_SURFACE, wrong ? wrong : o->description);
    if (s_busy && tried) {
        muse_charm_button_enable(main_action(list, NULL, install_label(), INSTALL), false);
        return;
    }
    snprintf(size, sizeof(size), "%u KB", (unsigned)(o->app.bytes + 1023) / 1024);
    if (!wrong) {
        note(list, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT,
             needs_charm            ? "Needs newer charm software."
             : update || !installed ? size
             : tried && s_updating  ? "Updated"
                                    : "Installed");
    }
    if (needs_charm) {
        main_action(list, MUSE_CHARM_ICON_SETTINGS, "Update Charm", SYSTEM);
    } else if (update || !installed) {
        if (result == MUSE_APPS_ONLINE_CHANGED) {
            main_action(list, MUSE_CHARM_ICON_REFRESH, "Refresh", RELOAD);
        } else if (result == MUSE_APPS_ONLINE_NO_WIFI) {
            main_action(list, MUSE_CHARM_ICON_WIFI, "Wi-Fi Settings", WIFI);
        } else if (result != MUSE_APPS_ONLINE_OK) {
            main_action(list, MUSE_CHARM_ICON_REFRESH, "Try Again", INSTALL);
        } else {
            lv_obj_t *b = main_action(list, MUSE_CHARM_ICON_DOWNLOAD, update ? "Update" : "Install", INSTALL);
            muse_charm_button_enable(b, !s_busy);   /* one download at a time */
        }
    }
    if (installed) {
        const char *open = "Open", *icon = MUSE_CHARM_ICON_PLAY_ARROW;
        lv_obj_t *b = update ? action(list, icon, open, MUSE_CHARM_ON_SURFACE, OPEN)
                             : main_action(list, icon, open, OPEN);
        muse_charm_button_enable(b, !s_busy);   /* they'd wait for the download */
        b = action(list, MUSE_CHARM_ICON_DELETE, "Remove", MUSE_CHARM_ERROR, REMOVE);
        muse_charm_group(b);
        muse_charm_button_enable(b, !s_busy);
    }
}

/* ---- Moving between them ---- */

/* The page's list: the first thing on the screen (muse_charm_list). */
static int scrolled(void)
{
    lv_obj_t *list = lv_obj_get_child(s_screen, 0);
    return list ? lv_obj_get_scroll_y(list) : 0;
}

static bool working(void)
{
    return s_next != NO_APP || muse_apps_online_busy();
}

/* MUSE_CHARM_STAY: the same page, where it was. */
static void build(muse_charm_move_t move)
{
    int count, scroll = move == MUSE_CHARM_STAY ? scrolled() : s_page == PAGE_LIST ? s_scroll : 0;
    s_busy = working();
    s_revision = muse_apps_store_revision();
    const muse_apps_online_t *apps = s_page == PAGE_LIST ? NULL : muse_apps_online_list(&count);
    lv_obj_clean(s_screen);
    if (s_page == PAGE_ASK) {
        muse_apps_ask_remove(s_screen, apps[s_app].app.name);
    } else {
        lv_obj_t *list = muse_charm_list(s_screen);
        if (s_page == PAGE_APP) {
            build_app(list, &apps[s_app]);
        } else {
            build_list(list);
        }
        lv_obj_update_layout(list);
        lv_obj_scroll_to_y(list, scroll, LV_ANIM_OFF);
    }
    muse_charm_slide_in(s_screen, move);
}

static void go(page_t page, muse_charm_move_t move)
{
    s_page = page;
    build(move);
}

static void load(void)
{
    s_installing = NO_APP;
    memset(s_results, 0, sizeof(s_results));
    muse_apps_online_reload();
    s_page = PAGE_LIST;
    build(MUSE_CHARM_STAY);
}

static void show(lv_obj_t *root, muse_charm_move_t move)
{
    s_screen = muse_apps_screen(root);
    lv_obj_add_event_cb(s_screen, on_deleted, LV_EVENT_DELETE, NULL);
    s_scroll = 0;
    s_failed[0] = '\0';
    memset(s_results, 0, sizeof(s_results));
    if (!muse_apps_online_open()) {
        s_installing = NO_APP;
    }
    go(PAGE_LIST, move);
}

void muse_apps_online_ui_show(lv_obj_t *root) { show(root, MUSE_CHARM_OPEN); }

void muse_apps_online_ui_from_home(bool store, bool from_left)
{
    s_from_home = store;
    s_from_left = from_left;
}

bool muse_apps_online_ui_return(lv_obj_t *root, bool back)
{
    if (!back) s_opened[0] = '\0';
    bool opens = !back && s_from_home;
    if (!opens && !s_opened[0]) return false;
    show(root, opens && !s_from_left ? MUSE_CHARM_OPEN : MUSE_CHARM_BACK);
    return true;
}

/* The list is there again: on to the page of the app that was opened from it. */
static void return_to_app(void)
{
    int count = 0;
    const muse_apps_online_t *apps = muse_apps_online_list(&count);
    for (int i = 0; apps && i < count; i++) {
        if (strcmp(apps[i].app.id, s_opened)) continue;
        s_app = i;
        go(PAGE_APP, MUSE_CHARM_STAY);
        break;
    }
    s_opened[0] = '\0';
}

bool muse_apps_online_ui_shown(void)
{
    return s_screen != NULL;
}

static void back(void)
{
    s_opened[0] = '\0';
    if (s_page == PAGE_LIST && s_from_home) {
        muse_apps_launcher_close();
    } else if (s_page == PAGE_LIST) {
        lv_obj_delete(s_screen);
        muse_apps_launcher_show(true);
    } else {
        go(s_page == PAGE_ASK ? PAGE_APP : PAGE_LIST, MUSE_CHARM_BACK);
    }
}

static void install(const muse_apps_online_t *apps, int i)
{
    muse_apps_entry_t mine;
    s_updating = muse_apps_store_find(apps[i].app.id, &mine);
    s_installing = i;
    s_results[i] = MUSE_APPS_ONLINE_OK;
    muse_apps_online_install(&apps[i]);
}

static void update_next(void)
{
    int count;
    const muse_apps_online_t *apps = muse_apps_online_list(&count);
    while (s_next < count && !can_update(&apps[s_next])) {
        s_next++;
    }
    if (s_next < count) {
        s_nth++;
        install(apps, s_next++);
    } else {
        s_next = NO_APP;
    }
}

/* Update All's app is done. It goes on after one that fails. */
static void update_done(muse_apps_online_result_t result)
{
    s_results[s_installing] = result;
    if (offline(result)) {
        s_next = NO_APP;
    } else {
        update_next();
    }
}

static void tapped(int what)
{
    if (s_busy && s_installing == NO_APP) {
        return;   /* the list isn't there */
    }
    if ((what == INSTALL || what == UPDATE_ALL) && muse_passcode_guest_blocks()) return;
    int count;
    const muse_apps_online_t *apps = muse_apps_online_list(&count);
    if (what >= 0) {
        if (s_page == PAGE_LIST && what < count) {
            s_scroll = scrolled();
            s_app = what;
            s_failed[0] = '\0';
            if (!s_busy && what != s_installing) {
                s_installing = NO_APP;   /* how another one went is old news */
            }
            go(PAGE_APP, MUSE_CHARM_OPEN);
        }
    } else if (what == UPDATE_ALL) {
        if (!s_busy && s_page == PAGE_LIST) {
            memset(s_results, 0, sizeof(s_results));
            s_next = s_nth = 0;
            s_updates = count_updates(apps, count);
            update_next();
            build(MUSE_CHARM_STAY);
        }
    } else if (what == RELOAD) {
        if (!s_busy) {
            load();
        }
    } else if (what == WIFI) {
        muse_ui_goto("settings/wifi");
    } else if (what == SYSTEM) {
        muse_ui_goto("settings/update");
    } else if (s_page == PAGE_APP) {
        switch (what) {
        case INSTALL:
            if (!s_busy) {
                s_failed[0] = '\0';
                install(apps, s_app);
                build(MUSE_CHARM_STAY);
            }
            break;
        case OPEN:
            if (muse_apps_store_open(&s_origin, apps[s_app].app.id)) {
                strcpy(s_opened, apps[s_app].app.id);
            } else {
                muse_apps_online_ui_open_failed("Busy. Try again.");
            }
            break;
        case REMOVE:
            go(PAGE_ASK, MUSE_CHARM_OPEN);
            break;
        }
    }
}

void muse_apps_online_ui_open_failed(const char *text)
{
    s_opened[0] = '\0';
    if (s_page == PAGE_APP) muse_apps_online_ui_note(text);
}

void muse_apps_online_ui_note(const char *text)
{
    snprintf(s_failed, sizeof(s_failed), "%s", text);
    if (s_page == PAGE_APP) build(MUSE_CHARM_STAY);
}

void muse_apps_online_ui_event(int type, int a, int b)
{
    if (type == MUSE_APPS_EV_ONLINE) {
        tapped(a);
    } else if ((type == MUSE_APP_EV_GESTURE && a == MUSE_APP_GESTURE_RIGHT) ||
               (type == MUSE_APP_EV_BUTTON && a == MUSE_APP_BUTTON_SECONDARY && b == MUSE_APP_BTN_DOWN)) {
        back();
    } else if (type == MUSE_APPS_EV_ANSWER && s_page == PAGE_ASK) {
        int count;
        if (a) {
            s_failed[0] = '\0';
            if (!muse_apps_store_remove(&s_origin, muse_apps_online_list(&count)[s_app].app.id)) strcpy(s_failed, "Busy. Try again.");
            if (!s_busy) {
                s_installing = NO_APP;
            }
        }
        go(PAGE_APP, MUSE_CHARM_BACK);
    }
}

void muse_apps_online_ui_frame(void)
{
    bool next = s_next != NO_APP && !muse_apps_online_busy();
    if (next) {
        update_done(muse_apps_online_result());
    }
    const char *failure = muse_apps_store_failure();
    if (failure) {
        muse_apps_online_ui_note(failure);
    }
    bool busy = working();
    if (busy) {
        muse_state_poke();   /* stays lit and open until it's done */
    }
    if (s_page != PAGE_ASK && (next || busy != s_busy || s_revision != muse_apps_store_revision())) {
        build(MUSE_CHARM_STAY);
    }
    if (s_opened[0] && s_page == PAGE_LIST && !busy) return_to_app();
}

/* ---- The "usage" device ---- */

/* The app gives way to the keyboard, which comes back to it. */
static int ask_server(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    (void)dev, (void)action, (void)params, (void)n, (void)text;
    if (muse_passcode_guest_blocks()) return 0;
    char app[MUSE_APPS_ID_MAX];
    muse_apps_running_id(app, sizeof(app));
    muse_app_view_lock();
    muse_ui_goto("settings");   /* before the app goes: never the face between */
    muse_settings_ui_ask_usage_server(app);
    muse_apps_launcher_close();
    muse_app_view_unlock();
    return 0;
}

void muse_apps_online_ui_init(void)
{
    static const capability_action_t ACTION = {
        "address", "Asks for the address of the computer that knows the limits, on the gadget's keyboard.", NULL, 0, false
    };
    static const capability_t DEVICE = {
        .name = "usage",
        .desc = "Claude and Codex usage limits, from the owner's computer: file_read(\"/usage\").",
        .actions = &ACTION,
        .n_actions = 1,
        .call = ask_server,
    };
    capabilities_registry_register(&DEVICE);
}
