/* Speech on the microSD card. The gadget records and plays it (its "recorder" device), so a recording goes on when this app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.16\",\"name\":\"recorder\",\"title\":\"Recorder\",\"icon\":\"mic\",\"color\":\"red\","
                "\"description\":\"Record notes and meetings on your microSD card.\",\"requires\":[\"recorder\"]}");

/* The device's readings, states and actions, in the order it describes them. */
enum { STATE, SECONDS, LENGTH, RECORDINGS, LEVEL, READINGS };
enum { IDLE, RECORDING, PAUSED, PLAYING, HELD };
enum { RECORD, PAUSE, STOP, PLAY, SEEK, DELETE, RENAME };
enum { MESSAGE, LIST, LIVE, PLAYER, QUESTION };
enum { TICK = 1, MAX = 50, NAME = 251, STEPS = 1000, SKIP_S = 10, RED = 0xff453a };   /* as the sign in the status bar */
enum { COLUMNS = 120, WAVE_H = 100, WAVE_FPS = 30, GAP = -1 };   /* 4 seconds of sound: every other column is a bar */

static int recorder, screen, asleep, seeking, read_op, stale;
static gadget_reading_t now;
static char text[MAX * (NAME + 12)];   /* a line for each recording: its name, a tab and its seconds */
static int count, chosen;
static struct {
    const char *name;
    int seconds, row;
} recordings[MAX];

static charm_row_style_t style;
static charm_clock_t face;
static charm_seek_t seek;
static charm_action_t main_button, pause, replay, forward, edit, remove, cancel;
static int times, wave;
static signed char levels[COLUMNS];   /* the newest last */
static int loudest;   /* since the last bar */

static int value(int reading) { return (int)now.v[reading]; }
static int call(int action, const char *name) { return dev_call(recorder, action, 0, 0, name); }

static int number(const char *digits, int n)
{
    int v = 0;
    for (; n; n--, digits++) v = *digits >= '0' && *digits <= '9' ? v * 10 + *digits - '0' : -10000;
    return v;
}

/* "Dec 26" and "2:05 PM" of Recording_20261226-140503; its name and nothing if it has no time. */
static const char *date_text(char *to, const char *name, char *time)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int length = 0;
    while (name[length]) length++;
    int month = length < 25 ? 0 : number(name + 14, 2), minute = length < 25 ? 0 : number(name + 19, 2) * 60 + number(name + 21, 2);
    *time = 0;
    if (month < 1 || month > 12 || minute < 0 || minute >= 24 * 60) return name;
    for (int i = 0; i < 3; i++) to[i] = months[(month - 1) * 3 + i];
    to[3] = ' ';
    charm_add_number(to + 4, number(name + 16, 2));
    charm_clock_text(time, minute, ' ');
    return to;
}

/* A recording's title and what is under it: its own name (after the date in the file's) over its date and time, or without one the
 * date over the time. */
static void name_text(const char *name, char *title, char *under)
{
    char date[NAME], time[12];
    const char *shown = date_text(date, name, time), *own = name;
    while (*own && *own != ' ') own++;
    if (*time && *own) {
        charm_add_text(title, own + 1);
        charm_add_text(charm_add_text(charm_add_text(under, shown), ", "), time);
    } else {
        charm_add_text(title, shown);
        charm_add_text(under, time);
    }
}

/* ---- Screens ---- */

/* A name on one line, however long it is. */
static void name_label(int y, int width, int color, int long_mode, const char *name)
{
    int l = charm_lines(y, width, color);
    ui_set(l, P_MAX_HEIGHT, ui_text_height(FONT_BODY, charm_px(width), "A"));
    ui_set(l, P_LONG_MODE, long_mode);
    ui_set_text(l, P_TEXT, name);
}

static void start(int next)
{
    screen = next;
    seeking = wave = 0;
    sys_frame_rate(0);
    main_button = pause = replay = forward = edit = remove = cancel = (charm_action_t){0, 0};
    ui_clean(UI_ROOT);
}

/* Voice Memos' button: a red disc, or a square to stop, in a thin ring. */
static charm_action_t red_button(int y, int recording)
{
    charm_action_t a = charm_icon_action(0, y, 84, 0);
    ui_set_text(a.label, P_TEXT, "");
    ui_set(a.button, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    ui_style(a.button, STATE_PRESSED, P_BG_COLOR, MUSE_CHARM_SURFACE);
    ui_set(a.button, P_BORDER_WIDTH, charm_px(2));
    ui_set(a.button, P_BORDER_COLOR, MUSE_CHARM_OUTLINE);
    int size = recording ? 34 : 70, shape = charm_shape(a.button, size, size, 7, RED);
    if (!recording) ui_set(shape, P_RADIUS, RADIUS_CIRCLE);
    ui_align(shape, ALIGN_CENTER, 0, 0);
    return a;
}

static void show_message(const char *message, const char *action)
{
    start(MESSAGE);
    main_button = charm_message(message, action);
}

/* The levels as bars around the middle. A layer is drawn over the one before it. */
static void show_wave(void)
{
    enum { REACH, UNDER, LAYERS };
    const int colors[1 + LAYERS] = {MUSE_CHARM_BACKGROUND, value(STATE) == RECORDING ? RED : MUSE_CHARM_OUTLINE, MUSE_CHARM_BACKGROUND};
    static unsigned short bars[LAYERS][COLUMNS];
    int full = charm_px(WAVE_H);
    for (int i = 0; i < COLUMNS; i++) {
        int tall = levels[i] == GAP ? 0 : charm_px(2) + (full - charm_px(2)) * levels[i] / 100;
        bars[REACH][i] = (unsigned short)((full + tall) / 2);
        bars[UNDER][i] = (unsigned short)((full - tall) / 2);
    }
    ui_plot_bars(wave, COLUMNS, bars, sizeof bars, colors, sizeof colors);
}

static void show_time(void)
{
    if (screen == LIVE) {
        charm_clock_show(&face, (int)(now.v[SECONDS] * 1000), 0);
    } else if (screen == PLAYER && !seeking) {
        char both[24], *end = charm_time(both, value(SECONDS));
        *charm_time(charm_add_text(end, " / "), value(LENGTH)) = 0;
        ui_set_text(times, P_TEXT, both);
        charm_seek_show(seek, value(LENGTH) ? (int)(now.v[SECONDS] * STEPS / now.v[LENGTH]) : 0);
    }
}

static void show_live(void)
{
    int on = value(STATE) == RECORDING;
    if (screen != LIVE) {
        start(LIVE);
        wave = ui_create(W_PLOT, UI_ROOT);
        ui_set(wave, P_WIDTH, charm_px(240));
        ui_set(wave, P_HEIGHT, charm_px(WAVE_H));
        ui_set(wave, P_CLICKABLE, 0);
        ui_align(wave, ALIGN_CENTER, 0, charm_px(-26));
        main_button = red_button(-26, 1);
        face = charm_clock(52);
        ui_align(face.title, ALIGN_CENTER, 0, charm_px(-92));
        pause = charm_icon_action(0, 92, 48, 0);
        for (int i = 0; i < COLUMNS; i++) levels[i] = i % 2 ? 0 : GAP;
        loudest = 0;
    }
    ui_set_text(face.title, P_TEXT, on ? "Recording" : "Paused");
    ui_set(face.title, P_TEXT_COLOR, on ? RED : MUSE_CHARM_ON_SURFACE);
    ui_set_text(pause.label, P_TEXT, on ? MUSE_CHARM_ICON_PAUSE : MUSE_CHARM_ICON_PLAY_ARROW);
    sys_frame_rate(on && !asleep ? WAVE_FPS : 0);
    show_wave();
    show_time();
}

/* As Voice Memos: the button, then the recordings under it. */
static void show_list(void)
{
    char title[NAME], time[24];
    start(LIST);
    int list = charm_list("Recorder"), top = charm_shape(list, CHARM_LIST_WIDTH, 100, 0, MUSE_CHARM_BACKGROUND);
    main_button = red_button(0, 0);
    ui_set_parent(main_button.button, top);
    ui_align(main_button.button, ALIGN_TOP_MID, 0, 0);
    ui_set(main_button.button, P_EVENT_BUBBLE, 1);
    ui_set(top, P_EVENT_BUBBLE, 1);
    for (int i = 0; i < count; i++) {
        name_text(recordings[i].name, title, time);
        charm_action_t r = charm_row(list, style, title);
        charm_row_detail(r, time);
        ui_set(r.label, P_MAX_HEIGHT, ui_text_height(FONT_BODY, charm_px(CHARM_LIST_WIDTH), "A"));   /* the detail is under it */
        int length = charm_label(r.button, FONT_SMALL, 0);
        ui_align(length, ALIGN_RIGHT_MID, charm_px(-14), charm_px(11));
        ui_set(length, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
        *charm_time(time, recordings[i].seconds) = 0;
        ui_set_text(length, P_TEXT, time);
        recordings[i].row = r.button;
    }
    if (chosen && count) ui_scroll_to_view(recordings[chosen < count ? chosen : count - 1].row, 0);   /* where it was */
}

static void show_player(void)
{
    if (screen != PLAYER) {
        char title[NAME], time[24];
        start(PLAYER);
        name_text(recordings[chosen].name, title, time);
        name_label(-92, 200, MUSE_CHARM_ON_SURFACE, LONG_SCROLL_CIRCULAR, title);
        int at = charm_label(UI_ROOT, FONT_BODY, -73);
        ui_set(at, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
        ui_set_text(at, P_TEXT, time);
        times = charm_label(UI_ROOT, FONT_BODY, -54);
        ui_set(times, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
        seek = charm_seek_bar(-30, 180, STEPS);
        replay = charm_icon_action(-68, 22, 52, 0);
        ui_set_text(replay.label, P_TEXT, MUSE_CHARM_ICON_REPLAY_10);
        main_button = charm_icon_action(0, 22, 72, 1);
        forward = charm_icon_action(68, 22, 52, 0);
        ui_set_text(forward.label, P_TEXT, MUSE_CHARM_ICON_FORWARD_10);
        int renames = dev_action(recorder, "rename") == RENAME;   /* else the firmware is older */
        if (renames) {
            edit = charm_icon_action(-34, 88, 48, 0);
            ui_set_text(edit.label, P_TEXT, MUSE_CHARM_ICON_EDIT);
        }
        remove = charm_icon_action(renames ? 34 : 0, 88, 48, 0);
        ui_set_text(remove.label, P_TEXT, MUSE_CHARM_ICON_DELETE);
    }
    ui_set_text(main_button.label, P_TEXT, value(STATE) == PLAYING ? MUSE_CHARM_ICON_PAUSE : MUSE_CHARM_ICON_PLAY_ARROW);
    show_time();
}

static void show_question(void)
{
    char title[NAME], under[24];
    start(QUESTION);
    ui_set_text(charm_lines(-54, 204, MUSE_CHARM_ON_SURFACE), P_TEXT, "Delete this recording?");
    name_text(recordings[chosen].name, title, under);
    name_label(*under ? -28 : -20, 204, MUSE_CHARM_ON_SURFACE_VARIANT, LONG_DOTS, title);
    ui_set_text(charm_lines(-12, 204, MUSE_CHARM_ON_SURFACE_VARIANT), P_TEXT, under);
    cancel = charm_icon_action(-36, 44, 60, 0);
    ui_set_text(cancel.label, P_TEXT, MUSE_CHARM_ICON_CLOSE);
    main_button = charm_icon_action(36, 44, 60, 1);
    ui_set_text(main_button.label, P_TEXT, MUSE_CHARM_ICON_CHECK);
}

/* ---- The device ---- */

static void read_list(void)
{
    stale = 1;
    if (read_op) return;
    stale = 0;
    read_op = file_read("/recorder/list", 0, text, sizeof text - 1);
    if (read_op < 0) read_op = 0;
}

static void list_read(int length)
{
    char *at = text;
    text[length > 0 ? length : 0] = 0;
    for (count = 0; count < MAX && *at; count++) {
        recordings[count].name = at;
        while (*at && *at != '\t') at++;
        if (*at) *at++ = 0;
        recordings[count].seconds = 0;
        for (; *at && *at != '\n'; at++) recordings[count].seconds = recordings[count].seconds * 10 + *at - '0';
        if (*at) at++;
    }
}

/* The device changed, or time passed. */
static void refresh(void)
{
    int before = value(STATE);
    if (dev_read(recorder, &now, sizeof now) < READINGS) return;   /* still reading the card */
    int state = value(STATE);
    if (state == RECORDING || state == PAUSED) {
        show_live();
    } else if (value(RECORDINGS) < 0) {
        if (screen != MESSAGE || !main_button.button) show_message("Insert a microSD card formatted as FAT32.", "Try Again");
    } else if (screen == LIVE) {   /* saved: it's the first of the list */
        read_list();
    } else if (screen == MESSAGE || (screen == LIST && value(RECORDINGS) != count)) {
        read_list();
    } else if (screen == PLAYER && (state == PLAYING || state == HELD)) {
        if (state != before) show_player();
        else show_time();
    }
}

static void open_card(void)
{
    show_message("Reading your card...", 0);
    if (dev_open(recorder, 0) < 0) show_message("There isn't enough memory now.", "Try Again");
    else refresh();   /* what is recorded already */
}

static void go_to(float seconds)
{
    float end = now.v[LENGTH];
    seconds = seconds < 0 ? 0 : seconds > end ? end : seconds;
    dev_call(recorder, SEEK, &seconds, sizeof seconds, "");
}

/* ---- Input ---- */

static void back(void)
{
    if (screen == QUESTION) {
        show_player();
    } else if (screen == PLAYER) {
        call(STOP, "");
        show_list();
    } else {
        sys_exit();
    }
}

static void press_main(void)
{
    if (!main_button.button) return;
    if (screen == MESSAGE) {
        dev_close(recorder);
        open_card();
    } else if (screen == LIST) {
        if (!call(RECORD, "")) chosen = 0;   /* the new one */
    } else if (screen == LIVE) {
        call(STOP, "");
    } else if (screen == PLAYER) {
        call(value(STATE) == PLAYING ? PAUSE : PLAY, "");
    } else if (screen == QUESTION) {
        call(DELETE, recordings[chosen].name);
        screen = LIVE;   /* as after a new one: the list comes when it's read */
    }
}

static void tapped(int button)
{
    if (button == main_button.button) press_main();
    else if (button == pause.button) call(value(STATE) == RECORDING ? PAUSE : RECORD, "");
    else if (button == replay.button) go_to(now.v[SECONDS] - SKIP_S);
    else if (button == forward.button) go_to(now.v[SECONDS] + SKIP_S);
    else if (button == edit.button) call(PAUSE, ""), call(RENAME, recordings[chosen].name);
    else if (button == remove.button) call(PAUSE, ""), show_question();
    else if (button == cancel.button) show_player();
    for (int i = 0; screen == LIST && i < count; i++) {
        if (button != recordings[i].row) continue;
        chosen = i;
        if (call(PLAY, recordings[i].name)) return;
        now.v[STATE] = PLAYING;
        now.v[SECONDS] = 0;
        now.v[LENGTH] = (float)recordings[i].seconds;
        show_player();
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
    style = charm_row_style();
    recorder = dev_find("recorder");
    open_card();
    sys_timer(TICK, 500, 1);   /* twice a second: no second is skipped */
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b), touched = charm_tap(type, a, b);
    if (!seeking && charm_back(type, a, button)) {   /* a drag along the bar isn't a swipe */
        back();
    } else if (button == BUTTON_PRIMARY) {
        press_main();
    } else if (type == EV_DEV_EVENT) {
        refresh();
    } else if (type == EV_TIMER) {
        if (screen == PLAYER && !asleep) refresh();   /* on_frame has the rest */
    } else if (type == EV_DONE && a == read_op) {
        read_op = 0;
        list_read(b);
        if (stale) read_list();
        else if (value(STATE) != RECORDING && value(STATE) != PAUSED && screen != PLAYER) show_list();
    } else if (type == EV_SCREEN) {
        asleep = !a;
        if (asleep) sys_frame_rate(0);
        else refresh();
    } else if (touched) {
        tapped(touched);
    } else if (type == EV_UI && a == seek.bar && screen == PLAYER) {
        int at = ui_get(seek.bar, P_VALUE);
        charm_seek_show(seek, at);
        seeking = b != UI_RELEASED;
        if (!seeking) go_to(at * now.v[LENGTH] / STEPS);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms;
    if (screen != LIVE || dev_read(recorder, &now, sizeof now) < READINGS) return;
    if (value(LEVEL) > loudest) loudest = value(LEVEL);
    int bar = levels[COLUMNS - 1] == GAP;
    for (int i = 1; i < COLUMNS; i++) levels[i - 1] = levels[i];
    levels[COLUMNS - 1] = (signed char)(bar ? loudest : GAP);
    if (bar) loudest = 0;
    show_wave();
    show_time();
}
