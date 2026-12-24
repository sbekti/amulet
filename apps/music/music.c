/* Songs on the microSD card. The gadget plays them (its "music" device), so they go on when this app closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.9\",\"name\":\"music\",\"title\":\"Music\",\"icon\":\"music\",\"color\":\"pink\","
                "\"description\":\"Play MP3s from your microSD card.\",\"requires\":[\"music\"]}");

/* The music device's readings and actions, in the order it describes them. */
enum { PLAYING, SONG, SONGS, PROGRESS, LENGTH, HERE, SHUFFLED, REPEATED, READINGS };
enum { PLAY, PAUSE, SEEK, SHOW_VOLUME, OPEN, SKIP, SHUFFLE, REPEAT };
enum { REPEAT_OFF, REPEAT_FOLDER, REPEAT_SONG };
enum { MESSAGE, LIST, PLAYER, BARS };
enum { FOLDER = 1, NAME = 2 };   /* what to read */
enum { MAX_ROWS = 100, MAX_OBJECTS = 240, NAMES = 32768, STEPS = 1000, TICK = 1, TWICE_MS = 400, BAR_COUNT = 19, BAR_ROWS = 20, BARS_FPS = 20 };

static int32_t music;
static gadget_reading_t now;
static int screen, seeking, asleep;
static int wanted, reading, read_op, bars_op;

/* The shown folder: its folders, then its songs. */
static char names[NAMES + 1];   /* fits the 64 KB an app's memory takes anyway */
static const char *folder;      /* empty for the main one, NULL before it's read */
static const char *titles[MAX_ROWS];
static int count, folders, entries;   /* `entries` counts those the rows have no room for too */
static char left[96];           /* the folder just left for the one above */
static char song[200];          /* what plays: its title, and its artist or nothing */
static const char *artist = "";

static charm_row_style_t row_style;
static int list, marked, mark;
static charm_action_t rows[MAX_ROWS], current;
static int title, place, cover;
static charm_seek_t seek;
/* The analyser: charts on top of each other, from the back: the peaks, the black under them, the bars in three tones, then
 * black lines that cut them into segments. So one area is redrawn, not one for each bar. Each shape costs time as well:
 * a chart leaves out the bars that wouldn't show. */
enum { PEAKS, GAPS, HIGH, MIDDLE, LOW, CHARTS, NO_BAR = 0x7fffffff };
static struct {
    int chart, series, values[BAR_COUNT];
} charts[CHARTS];
static struct {
    unsigned char now[BAR_COUNT];   /* how loud the sound is, 0 to 255 */
    float loudest;                  /* of late: a quiet song fills the screen too */
    /* On screen, 0 to 100. */
    float level[BAR_COUNT], peak[BAR_COUNT], speed[BAR_COUNT];
} bars;

static struct time_label {
    int label, shown;
} elapsed, total;
static charm_action_t retry, previous, play, next, shuffle, volume, repeat;
static int one;   /* in the repeat icon */

static int value(int reading) { return (int)now.v[reading]; }

static void command(int action) { dev_call(music, action, 0, 0, ""); }
static void command_to(int action, float where) { dev_call(music, action, &where, sizeof where, ""); }

static char *digits(char *out, int n)
{
    if (n >= 10) out = digits(out, n / 10);
    *out++ = (char)('0' + n % 10);
    *out = 0;
    return out;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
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
    int row = value(HERE) ? folders + value(HERE) : 0;
    if (row == marked) return;
    if (marked) {
        ui_set(rows[marked - 1].button, P_BG_COLOR, MUSE_CHARM_SURFACE);
        charm_row_indent(rows[marked - 1], 14);
    }
    marked = row <= count ? row : 0;
    ui_set(mark, P_HIDDEN, !marked);
    if (!marked) return;
    ui_set(rows[marked - 1].button, P_BG_COLOR, MUSE_CHARM_PRIMARY_CONTAINER);
    charm_row_indent(rows[marked - 1], 44);
    ui_set_parent(mark, rows[marked - 1].button);
    ui_align(mark, ALIGN_LEFT_MID, charm_px(14), 0);
}

static void show_title(void)
{
    title = text(FONT_BODY, -88, MUSE_CHARM_ON_SURFACE);
    ui_set(title, P_LONG_MODE, LONG_SCROLL_CIRCULAR);
    place = text(FONT_BODY, -65, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(place, P_MAX_HEIGHT, ui_text_height(FONT_BODY, charm_px(180), "A"));
    ui_set(place, P_LONG_MODE, LONG_DOTS);
}

/* Its title, then its artist or else its place in the folder. */
static void show_song(void)
{
    char at[16];
    if (!*artist) {
        char *p = digits(at, value(SONG));
        *p++ = ' ', *p++ = 'o', *p++ = 'f', *p++ = ' ';
        digits(p, value(SONGS));
    }
    ui_set_text(title, P_TEXT, song);
    ui_set_text(place, P_TEXT, *artist ? artist : at);
}

static void update(void)
{
    if (screen == LIST) {
        mark_song();
    } else if (screen == PLAYER) {
        static int shown, shown_playing, shown_shuffled, shown_repeated;
        int number = value(SONG), songs = value(SONGS), shuffled = value(SHUFFLED), repeated = value(REPEATED);
        if (!title) {
            show_title();
            shown = 0;
            shown_playing = shown_shuffled = shown_repeated = -1;
        }
        if (number != shown || shuffled != shown_shuffled || repeated != shown_repeated) {
            int around = repeated == REPEAT_FOLDER;
            show_song();
            enable(previous, number > 1 || around);
            enable(next, number < songs || around);
            charm_toggle(shuffle, shuffled);
            charm_toggle(repeat, repeated);
            ui_set(one, P_HIDDEN, repeated != REPEAT_SONG);
            /* Shuffling only moves the song. The cover before stays until the new one is read. */
            if (number != shown && (!shown || shuffled == shown_shuffled)) ui_image_load(cover, "/music/cover");
            shown = number;
            shown_shuffled = shuffled;
            shown_repeated = repeated;
        }
        if (value(PLAYING) != shown_playing) {
            shown_playing = value(PLAYING);
            ui_set_text(play.label, P_TEXT, shown_playing ? CHARM_ICON_PAUSE : CHARM_ICON_PLAY);
        }
        if (!seeking) {
            charm_seek_show(seek, (int)(now.v[PROGRESS] * (STEPS / 100)));
            show_elapsed(now.v[PROGRESS]);
        }
        show_time(&total, value(LENGTH));
    } else if (screen == BARS && value(PLAYING)) {
        sys_frame_rate(BARS_FPS);
    }
}

/* ---- The screens: one exists at a time ---- */

static void clear(int next_screen)
{
    ui_clean(UI_ROOT);
    if (screen == BARS) sys_frame_rate(0);
    screen = next_screen;
    title = marked = seeking = 0;
    current.button = 0;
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

static void note(const char *text)
{
    int l = ui_create(W_LABEL, list);
    ui_set(l, P_TEXT_FONT, FONT_BODY);
    ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set(l, P_TEXT_LETTER_SPACE, 1);
    ui_set(l, P_PAD_BOTTOM, charm_px(8));
    ui_set_text(l, P_TEXT, text);
}

static void show_list(void)
{
    clear(LIST);
    list = charm_list(*folder ? folder : "Music");
    ui_set(list, P_PAD_ROW, 0);
    if (value(SONG) && !value(HERE)) {   /* the way back to a song of another folder */
        current = charm_row(list, row_style, song);
        ui_set(current.button, P_BG_COLOR, MUSE_CHARM_PRIMARY_CONTAINER);
        charm_row_icon(current, CHARM_ICON_PLAY);
    }
    if (entries > count) {
        char text[32] = "First ", *p = digits(text + 6, count);
        *p++ = ' ', *p++ = 'o', *p++ = 'f', *p++ = ' ';
        digits(p, entries);
        note(text);
    }
    if (!count) note("No songs here");
    int from = 0;
    for (int i = 0; i < count; i++) {
        rows[i] = charm_row(list, row_style, titles[i]);
        if (i >= folders) continue;
        charm_row_icon(rows[i], CHARM_ICON_FOLDER);
        if (same(titles[i], left)) from = i + 1;
    }
    left[0] = 0;
    mark = ui_create(W_LABEL, list);
    ui_set(mark, P_TEXT_FONT, FONT_ICON);
    ui_set(mark, P_TEXT_COLOR, MUSE_CHARM_PRIMARY);
    ui_set(mark, P_HIDDEN, 1);
    ui_set_text(mark, P_TEXT, CHARM_ICON_PLAY);
    update();
    if (marked) from = marked;
    if (from) {   /* in view, and the one after it */
        ui_scroll_to_view(rows[from < count ? from : from - 1].button, 0);
        ui_scroll_to_view(rows[from - 1].button, 0);
    }
}

static void draw_bars(void)
{
    for (int i = 0; i < BAR_COUNT; i++) {
        int level = (int)(bars.level[i] * BAR_ROWS / 100), peak = (int)(bars.peak[i] * BAR_ROWS / 100);
        charts[LOW].values[i] = !level ? NO_BAR : level < BAR_ROWS / 2 ? level : BAR_ROWS / 2;
        charts[MIDDLE].values[i] = level <= BAR_ROWS / 2 ? NO_BAR : level < BAR_ROWS * 3 / 4 ? level : BAR_ROWS * 3 / 4;
        charts[HIGH].values[i] = level > BAR_ROWS * 3 / 4 ? level : NO_BAR;
        charts[PEAKS].values[i] = peak > level ? peak : NO_BAR;
        charts[GAPS].values[i] = peak > level + 1 ? peak - 1 : NO_BAR;
    }
    for (int i = 0; i < CHARTS; i++) ui_chart_set(charts[i].chart, charts[i].series, charts[i].values, sizeof charts[i].values);
}

/* A bar jumps up with the sound and falls slowly. Its peak waits, then falls ever faster. */
static void move_bars(void)
{
    int still = 1;
    bars.loudest *= 0.995f;   /* half in 7 seconds */
    if (bars.loudest < 40) bars.loudest = 40;
    for (int i = 0; i < BAR_COUNT; i++) {
        if (bars.loudest < bars.now[i]) bars.loudest = bars.now[i];
    }
    for (int i = 0; i < BAR_COUNT; i++) {
        float level = bars.level[i] - 8, peak = bars.peak[i] - bars.speed[i], now = bars.now[i] * 100 / bars.loudest;
        if (level < now) level = now;
        bars.speed[i] += 0.4f;
        if (peak <= level) {
            peak = level;
            bars.speed[i] = 0;
        }
        still = still && peak <= 0;
        bars.level[i] = level;
        bars.peak[i] = peak;
    }
    draw_bars();
    if (still && !value(PLAYING)) sys_frame_rate(0);
}

static int bars_chart(int width, int lines)
{
    int chart = ui_create(W_CHART, UI_ROOT);
    ui_set(chart, P_WIDTH, charm_px(width));
    ui_set(chart, P_HEIGHT, charm_px(140));
    ui_set(chart, P_BG_OPA, 0);
    ui_set(chart, P_BORDER_WIDTH, 0);
    ui_set(chart, P_RADIUS, 0);
    ui_set(chart, P_PAD_ALL, 0);
    ui_set(chart, P_PAD_COLUMN, charm_px(2));
    ui_set(chart, P_CLICKABLE, 0);
    ui_set(chart, P_CHART_TYPE, CHART_BAR);
    ui_set(chart, P_POINT_COUNT, BAR_COUNT);
    ui_set(chart, P_MAX_VALUE, BAR_ROWS);
    ui_set(chart, P_HOR_DIV_LINES, lines);
    ui_set(chart, P_VER_DIV_LINES, 0);
    ui_set(chart, P_LINE_WIDTH, charm_px(2));
    ui_set(chart, P_LINE_COLOR, MUSE_CHARM_BACKGROUND);
    ui_style(chart, PART_ITEMS, P_RADIUS, 0);
    ui_align(chart, ALIGN_CENTER, 0, charm_px(26));
    return chart;
}

static void show_bars(void)
{
    clear(BARS);
    show_title();
    show_song();
    static const int COLORS[CHARTS] = { MUSE_CHARM_ON_SURFACE, MUSE_CHARM_BACKGROUND, MUSE_CHARM_PRIMARY, 0xa48fd6, 0x6f5aa8 };
    for (int i = 0; i < CHARTS; i++) {
        charts[i].chart = bars_chart(188, 0);
        charts[i].series = ui_chart_series(charts[i].chart, COLORS[i]);
    }
    bars_chart(190, BAR_ROWS + 1);   /* a line ends a pixel early */
    charm_page_dots(UI_ROOT, 2, 1);
    for (int i = 0; i < BAR_COUNT; i++) bars.now[i] = 0, bars.level[i] = bars.peak[i] = bars.speed[i] = 0;
    draw_bars();
    sys_frame_rate(BARS_FPS);
}

/* A part of the "1" that makes the repeat icon Material's repeat_one, in 480ths of the screen. The font has no room for both. */
static int stroke(int parent, int x, int y, int width, int height)
{
    int o = ui_create(W_OBJ, parent);
    ui_set(o, P_WIDTH, charm_px(width) / 2);
    ui_set(o, P_HEIGHT, charm_px(height) / 2);
    ui_set(o, P_BG_COLOR, MUSE_CHARM_PRIMARY);
    ui_set(o, P_CLICKABLE, 0);
    ui_align(o, ALIGN_CENTER, charm_px(x) / 2, charm_px(y) / 2);
    return o;
}

static void show_player(void)
{
    clear(PLAYER);
    cover = ui_create(W_IMAGE, UI_ROOT);
    ui_set(cover, P_WIDTH, charm_px(240));
    ui_set(cover, P_HEIGHT, charm_px(240));
    ui_set(cover, P_INNER_ALIGN, IMAGE_COVER);
    ui_set(cover, P_IMAGE_OPA, 0);
    ui_align(cover, ALIGN_CENTER, 0, 0);
    seek = charm_seek_bar(-37, 180, STEPS);
    elapsed = time_label(-65, TEXT_ALIGN_LEFT);
    total = time_label(65, TEXT_ALIGN_RIGHT);
    previous = icon(CHARM_ICON_PREVIOUS, -68, 18, 48, 0);
    play = icon(CHARM_ICON_PLAY, 0, 18, 72, 1);
    next = icon(CHARM_ICON_SKIP, 68, 18, 48, 0);
    shuffle = icon(CHARM_ICON_SHUFFLE, -68, 86, 48, 0);
    volume = icon(CHARM_ICON_VOLUME, 0, 86, 48, 0);
    repeat = icon(CHARM_ICON_REPEAT, 68, 86, 48, 0);
    one = stroke(repeat.button, -1, 0, 6, 12);
    ui_set(one, P_BG_OPA, 0);
    stroke(one, 2, 0, 3, 12);
    stroke(one, -1, -3, 3, 2);
    charm_page_dots(UI_ROOT, 2, 0);
    update();
}

/* ---- The card ---- */

static void open_card(void)
{
    folder = 0;
    wanted = FOLDER | NAME;
    show_message("Reading your card...", 0);
    dev_open(music, 0);
}

/* The rows on screen aren't the shown folder's yet. */
static int changing(void) { return wanted & FOLDER || (read_op && reading == FOLDER); }

/* One at a time. */
static void read_wanted(void)
{
    if (read_op || !wanted) return;
    reading = wanted & FOLDER ? FOLDER : NAME;
    wanted &= ~reading;
    read_op = reading == FOLDER ? file_read("/music/folder", 0, names, NAMES)
                                : file_read("/music/song", 0, song, sizeof song - 1);
    if (read_op < 0) read_op = 0;
}

/* The device changed, or time passed. */
static void refresh(void)
{
    if (dev_read(music, &now, sizeof now) < READINGS) return;   /* still reading the card */
    if (value(SONGS) >= 0) {
        read_wanted();
        if (folder && !changing() && !asleep) update();
    } else if (screen != MESSAGE || wanted) {   /* until Try Again */
        wanted = 0;
        folder = 0;
        show_message("Your charm can't read a card. Insert a microSD card formatted as FAT32.", 1);
    }
}

/* Cuts the next line off *at. */
static char *line(char **at)
{
    char *start = *at, *end = start;
    while (*end && *end != '\n') end++;
    *at = *end ? end + 1 : end;
    *end = 0;
    return start;
}

static void folder_read(int bytes)
{
    if (bytes <= 0) return;
    int first = !folder;
    char *at = names;
    names[bytes] = 0;
    folder = line(&at);
    entries = count = folders = 0;
    for (char *n = line(&at); *n; n++) entries = entries * 10 + *n - '0';
    for (int objects = 0; *at && count < MAX_ROWS && objects < MAX_OBJECTS; count++) {
        char *end, *name = line(&at);
        for (end = name; *end; end++) {}
        titles[count] = name;
        objects += 2;
        if (end == name || end[-1] != '/') continue;
        end[-1] = 0;
        folders++;
        objects++;   /* its icon */
    }
    if (!entries && !*folder) {
        folder = 0;
        show_message("There are no songs yet. Add MP3 files or folders to the card.", 1);
    } else if (first && value(SONG)) {
        show_player();
    } else {
        show_list();
    }
}

static void song_read(int bytes)
{
    char *at = song;
    song[bytes > 0 ? bytes : 0] = 0;
    line(&at);
    artist = line(&at);
    if (title) show_song();
    if (current.button) ui_set_text(current.label, P_TEXT, song);
}

/* ---- What the person does ---- */

static void play_or_pause(void)
{
    if (value(PLAYING)) command(PAUSE);
    else if (value(SONG)) command_to(SKIP, 0);
}

/* The right button: at once, and a second press soon after is the next song instead. */
static void right_button(void)
{
    static uint32_t pressed;
    uint32_t at = sys_millis();
    if (at - pressed < TWICE_MS && value(SONG) && (value(SONG) < value(SONGS) || value(REPEATED) == REPEAT_FOLDER)) {
        pressed = 0;
        command_to(SKIP, 1);
        return;
    }
    pressed = at;
    play_or_pause();
}

static void open_folder(int number)
{
    wanted |= FOLDER;
    command_to(OPEN, (float)number);
}

static void back(void)
{
    if (screen == BARS) {
        show_player();
    } else if (screen == PLAYER) {
        show_list();
    } else if (screen == LIST && *folder) {
        if (changing()) return;
        int i = 0;
        for (; folder[i] && i < (int)sizeof left - 1; i++) left[i] = folder[i];
        left[i] = 0;
        open_folder(0);
    } else {
        sys_exit();
    }
}

static void tapped(int button)
{
    if (screen == MESSAGE) {
        dev_close(music);
        open_card();
    } else if (screen == LIST) {
        int row = 0;
        while (row < count && rows[row].button != button) row++;
        if (changing()) return;
        if (row < folders) {
            open_folder(row + 1);
            return;
        }
        int number = row - folders + 1;
        if (row == count && button != current.button) return;
        if (row < count && number != value(HERE)) {
            *song = 0;
            artist = "";
            command_to(PLAY, (float)number);
        }
        dev_read(music, &now, sizeof now);
        show_player();
    } else if (screen == PLAYER) {
        if (button == play.button) play_or_pause();
        else if (button == previous.button) command_to(SKIP, -1);
        else if (button == next.button) command_to(SKIP, 1);
        else if (button == volume.button) command(SHOW_VOLUME);
        else if (button == shuffle.button) command_to(SHUFFLE, (float)!value(SHUFFLED));
        else if (button == repeat.button) command_to(REPEAT, (float)((value(REPEATED) + 1) % 3));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
    row_style = charm_compact_row_style();
    music = dev_find("music");
    open_card();
    sys_timer(TICK, 500, 1);   /* twice a second: no second is skipped */
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int up = charm_button_up(type, a, b), touched = charm_tap(type, a, b);
    if (up == BUTTON_SECONDARY) {
        back();
    } else if (up == BUTTON_PRIMARY) {
        if (folder) right_button();
    } else if (type == EV_DEV_EVENT) {
        wanted |= NAME;
        refresh();
    } else if (type == EV_TIMER) {
        if (screen == PLAYER && value(PLAYING) && !asleep) refresh();
    } else if (type == EV_DONE && a == read_op) {
        read_op = 0;
        if (reading == FOLDER) folder_read(b);
        else song_read(b);
        read_wanted();
    } else if (type == EV_DONE && a == bars_op) {
        bars_op = 0;
        if (screen == BARS) move_bars();
    } else if (type == EV_SCREEN) {
        asleep = !a;
        if (!asleep) refresh();
    } else if (type == EV_UI && a == cover && screen == PLAYER) {
        ui_set(cover, P_IMAGE_OPA, b == UI_LOADED ? 255 : 0);   /* at once: each frame of a fade would take too long */
    } else if (touched) {
        tapped(touched);
    } else if (type == EV_UI && a == seek.bar && screen == PLAYER) {
        int at = ui_get(seek.bar, P_VALUE);
        float percent = (float)at / (STEPS / 100);
        charm_seek_show(seek, at);
        seeking = b != UI_RELEASED;
        if (seeking) show_elapsed(percent);
        else command_to(SEEK, percent);
    } else if (type == EV_GESTURE && a == GESTURE_RIGHT) {
        if (!seeking) back();   /* a drag along the bar isn't a swipe */
    } else if (type == EV_GESTURE && a == GESTURE_LEFT) {
        if (!seeking && screen == PLAYER) show_bars();
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (screen == BARS && !bars_op) bars_op = file_read("/music/bars", 0, bars.now, sizeof bars.now);
    if (bars_op < 0) bars_op = 0;
}
