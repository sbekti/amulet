/* Songs on the microSD card. The gadget plays them (its "music" device), so they go on when this app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.7\",\"name\":\"music\",\"title\":\"Music\",\"icon\":\"music\",\"color\":\"pink\","
                "\"description\":\"Play MP3s from your microSD card.\",\"requires\":[\"music\"]}");

/* The music device's readings and actions, in the order it describes them. */
enum { PLAYING, SONG, SONGS, PROGRESS, LENGTH, READINGS };
enum { PLAY, PAUSE, SEEK, SHOW_VOLUME };
enum { MESSAGE, LIST, PLAYER };
enum { MAX_SONGS = 100, NAMES = 32768, STEPS = 1000, TICK = 1, TWICE_MS = 400 };

static int32_t music;
static gadget_reading_t now;
static int ready, reading_names, screen, seeking, asleep;
static char names[NAMES + 1];   /* fits the 64 KB an app's memory takes anyway */
static const char *titles[MAX_SONGS];
static int count;

static charm_row_style_t row_style;
static int list, marked, mark;
static charm_action_t rows[MAX_SONGS];
static int title, place, bar;
static struct time_label {
    int label, shown;
} elapsed, total;
static charm_action_t retry, previous, play, next, volume;

static int value(int reading) { return (int)now.v[reading]; }

static void command(int action) { dev_call(music, action, 0, 0, ""); }
static void command_to(int action, float where) { dev_call(music, action, &where, sizeof where, ""); }

static char *digits(char *out, int n)
{
    if (n >= 100) *out++ = (char)('0' + n / 100 % 10);
    if (n >= 10) *out++ = (char)('0' + n / 10 % 10);
    *out++ = (char)('0' + n % 10);
    *out = 0;
    return out;
}

static int text(int font, int y, int color)
{
    int l = charm_label(UI_ROOT, font, y);
    ui_set(l, P_WIDTH, charm_px(180));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_TEXT_COLOR, color);
    ui_align(l, ALIGN_CENTER, 0, charm_px(y));
    return l;
}

/* Under an end of the seek bar. */
static struct time_label time_label(int x, int align)
{
    int l = text(FONT_BODY, 0, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(l, P_WIDTH, charm_px(50));
    ui_set(l, P_TEXT_ALIGN, align);
    ui_align(l, ALIGN_CENTER, charm_px(x), charm_px(-19));
    return (struct time_label){l, -1};
}

static charm_action_t icon(const char *glyph, int x, int y, int size, int primary)
{
    charm_action_t a = charm_icon_action(x, y, size, primary);
    ui_set_text(a.label, P_TEXT, glyph);
    return a;
}

static void enable(charm_action_t a, int on)
{
    ui_set(a.button, P_DISABLED, !on);
    ui_set(a.button, P_OPA, on ? 255 : 97);   /* Material's 38 % */
}

/* ---- What each screen shows ---- */

/* "3:45" */
static void show_time(struct time_label *l, int seconds)
{
    if (seconds == l->shown) return;
    l->shown = seconds;
    char text[16];
    char *p = digits(text, seconds / 60);
    *p++ = ':';
    *charm_two_digits(p, seconds % 60) = 0;
    ui_set_text(l->label, P_TEXT, text);
}

/* The time played, or the one under the finger. */
static void show_elapsed(float percent)
{
    show_time(&elapsed, (int)(percent * now.v[LENGTH] / 100));
}

static void mark_song(void)
{
    int song = value(SONG);
    if (song == marked) return;
    if (marked) {
        ui_set(rows[marked - 1].button, P_BG_COLOR, MUSE_CHARM_SURFACE);
        charm_row_indent(rows[marked - 1], 14);
    }
    marked = song >= 1 && song <= count ? song : 0;
    ui_set(mark, P_HIDDEN, !marked);
    if (!marked) return;
    ui_set(rows[marked - 1].button, P_BG_COLOR, MUSE_CHARM_PRIMARY_CONTAINER);
    charm_row_indent(rows[marked - 1], 44);
    ui_set_parent(mark, rows[marked - 1].button);
    ui_align(mark, ALIGN_LEFT_MID, charm_px(14), 0);
}

static void update(void)
{
    if (screen == LIST) {
        mark_song();
    } else if (screen == PLAYER) {
        static int shown, shown_playing;
        int song = value(SONG);
        if (!title) {
            title = text(FONT_BODY, -88, MUSE_CHARM_ON_SURFACE);
            ui_set(title, P_LONG_MODE, LONG_SCROLL_CIRCULAR);
            shown = 0;
            shown_playing = -1;
        }
        if (song != shown && song >= 1 && song <= count) {
            char at[16];
            char *p = digits(at, song);
            *p++ = ' ', *p++ = 'o', *p++ = 'f', *p++ = ' ';
            digits(p, count);
            ui_set_text(title, P_TEXT, titles[song - 1]);
            ui_set_text(place, P_TEXT, at);
            enable(previous, song > 1);
            enable(next, song < count);
            shown = song;
        }
        if (value(PLAYING) != shown_playing) {
            shown_playing = value(PLAYING);
            ui_set_text(play.label, P_TEXT, shown_playing ? CHARM_ICON_PAUSE : CHARM_ICON_PLAY);
        }
        if (!seeking) {
            ui_set(bar, P_VALUE, (int)(now.v[PROGRESS] * (STEPS / 100)));
            show_elapsed(now.v[PROGRESS]);
        }
        show_time(&total, value(LENGTH));
    }
}

/* ---- The screens: one exists at a time ---- */

static void clear(int next_screen)
{
    ui_clean(UI_ROOT);
    screen = next_screen;
    title = marked = seeking = 0;
}

static void show_message(const char *message, int can_retry)
{
    clear(MESSAGE);
    int l = text(FONT_BODY, 0, MUSE_CHARM_ON_SURFACE);
    ui_set_text(l, P_TEXT, message);
    ui_align(l, ALIGN_CENTER, 0, charm_px(can_retry ? -36 : 0));
    if (!can_retry) return;
    retry = charm_action(0, 62, 180, 1);
    ui_set_text(retry.label, P_TEXT, "Try Again");
}

static void show_list(void)
{
    clear(LIST);
    list = charm_list("Music");
    if (value(SONGS) > count) {
        int note = ui_create(W_LABEL, list);
        ui_set(note, P_TEXT_FONT, FONT_BODY);
        ui_set(note, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
        ui_set(note, P_TEXT_LETTER_SPACE, 1);
        ui_set(note, P_PAD_BOTTOM, charm_px(8));
        ui_set_text(note, P_TEXT, "First 100 songs");
    }
    for (int i = 0; i < count; i++) rows[i] = charm_row(list, row_style, titles[i]);
    mark = ui_create(W_LABEL, list);
    ui_set(mark, P_TEXT_FONT, FONT_ICON);
    ui_set(mark, P_TEXT_COLOR, MUSE_CHARM_PRIMARY);
    ui_set(mark, P_HIDDEN, 1);
    ui_set_text(mark, P_TEXT, CHARM_ICON_PLAY);
    update();
    if (marked) {   /* in view, and the one after it */
        ui_scroll_to_view(rows[marked < count ? marked : marked - 1].button, 0);
        ui_scroll_to_view(rows[marked - 1].button, 0);
    }
}

static void show_player(void)
{
    clear(PLAYER);
    place = text(FONT_BODY, -65, MUSE_CHARM_ON_SURFACE_VARIANT);
    bar = charm_seek_bar(-37, 180, STEPS);
    elapsed = time_label(-65, TEXT_ALIGN_LEFT);
    total = time_label(65, TEXT_ALIGN_RIGHT);
    previous = icon(CHARM_ICON_PREVIOUS, -68, 18, 48, 0);
    play = icon(CHARM_ICON_PLAY, 0, 18, 72, 1);
    next = icon(CHARM_ICON_SKIP, 68, 18, 48, 0);
    volume = icon(CHARM_ICON_VOLUME, 0, 86, 48, 0);
    update();
}

/* ---- The card ---- */

static void open_card(void)
{
    ready = 0;
    show_message("Reading your card...", 0);
    dev_open(music, 0);
}

/* The device changed, or time passed. */
static void refresh(void)
{
    if (dev_read(music, &now, sizeof now) < READINGS) return;   /* still reading the card */
    if (value(SONGS) > 0) {
        if (ready) update();
        else if (!reading_names) reading_names = file_read("/music", 0, names, NAMES);
        return;
    }
    if (ready != 2) {
        ready = 2;   /* no songs: until Try Again */
        show_message(value(SONGS) ? "Your charm can't read a card. Insert a microSD card formatted as FAT32."
                                  : "There are no songs yet. Add MP3 files to the card's main folder.", 1);
    }
}

static void split_names(int bytes)
{
    reading_names = count = 0;
    if (bytes <= 0) return;
    names[bytes] = 0;
    for (char *p = names, *line = p; *p && count < MAX_SONGS; p++) {
        if (*p != '\n') continue;
        *p = 0;
        titles[count++] = line;
        line = p + 1;
    }
    ready = 1;
    if (value(SONG)) show_player();
    else show_list();
}

/* ---- What the person does ---- */

static void play_or_pause(void)
{
    if (value(PLAYING)) command(PAUSE);
    else if (value(SONG)) command_to(PLAY, now.v[SONG]);
}

/* The right button: at once, and a second press soon after is the next song instead. */
static void right_button(void)
{
    static uint32_t pressed;
    uint32_t at = sys_millis();
    if (at - pressed < TWICE_MS && value(SONG) && value(SONG) < count) {
        pressed = 0;
        command_to(PLAY, now.v[SONG] + 1);
        return;
    }
    pressed = at;
    play_or_pause();
}

static void back(void)
{
    if (screen == PLAYER) show_list();
    else sys_exit();
}

static void tapped(int button)
{
    if (screen == MESSAGE) {
        dev_close(music);
        open_card();
    } else if (screen == LIST) {
        int song = 0;
        while (song < count && rows[song].button != button) song++;
        if (song == count) return;
        if (song + 1 != value(SONG)) command_to(PLAY, (float)(song + 1));
        dev_read(music, &now, sizeof now);
        show_player();
    } else {
        if (button == play.button) play_or_pause();
        else if (button == previous.button) command_to(PLAY, now.v[SONG] - 1);
        else if (button == next.button) command_to(PLAY, now.v[SONG] + 1);
        else if (button == volume.button) command(SHOW_VOLUME);
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    row_style = charm_row_style();
    music = dev_find("music");
    open_card();
    sys_timer(TICK, 500, 1);   /* twice a second: no second is skipped */
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int up = charm_button_up(type, a, b);
    if (up == BUTTON_SECONDARY) {
        back();
    } else if (up == BUTTON_PRIMARY) {
        if (ready == 1) right_button();
    } else if (type == EV_DEV_EVENT) {
        refresh();
    } else if (type == EV_TIMER) {
        if (screen == PLAYER && value(PLAYING) && !asleep) refresh();
    } else if (type == EV_DONE && a == reading_names) {
        split_names(b);
    } else if (type == EV_SCREEN) {
        asleep = !a;
        if (!asleep) refresh();
    } else if (type == EV_UI && b == UI_CLICKED) {
        tapped(a);
    } else if (type == EV_UI && a == bar && screen == PLAYER) {
        float percent = (float)ui_get(bar, P_VALUE) / (STEPS / 100);
        seeking = b != UI_RELEASED;
        if (seeking) show_elapsed(percent);
        else command_to(SEEK, percent);
    } else if (type == EV_GESTURE && a == GESTURE_RIGHT) {
        if (!seeking) back();   /* a drag along the bar isn't a swipe */
    }
}
