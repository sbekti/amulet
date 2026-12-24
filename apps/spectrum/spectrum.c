/* The 2.4 GHz band, live. The gadget listens (its "spectrum" device), which takes a restart and its radio: it is offline until this closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.11\",\"name\":\"spectrum\",\"title\":\"Spectrum\",\"icon\":\"chart\",\"color\":\"blue\","
                "\"description\":\"See Wi-Fi, Bluetooth and microwaves on the air.\",\"requires\":[\"spectrum\"]}");

/* The spectrum device's state, and its action. */
enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING };
enum { START };
/* Pages, in the order they are swiped through. */
enum { NONE = -1, LIVE, CHANNELS, FIND, PAGES };
/* A level is 1 dp wide: 312.5 kHz, from 2404.5 MHz. */
enum { BINS = 240, WIFI_CHANNELS = 13, FIRST_KHZ = 2404500, BIN_HZ = 312500 };
enum { FPS = 20, HOLD_FRAMES = FPS, LISTEN_FRAMES = 10 * FPS, IDLE_MS = 5 * 60 * 1000, TICK = 1, TICK_MS = 500 };
enum { SIDE = 16, TRACE_TOP = 56, TRACE = 62, WATER_TOP = 134, WATER = 92, HANDLE = 10, MARKER_TOP = TRACE_TOP - HANDLE };
enum { BAR_PITCH = 16, BAR_TOP = 80, BARS = 100 };
enum { SIGNAL = 0xa48fd6, QUIET = 0x6f5aa8 };   /* the trace; a bar behind the one that counts */

static int32_t device;
static int state, page = NONE, pages[PAGES], paused, asleep;
static int seen, load_op, save_op, sweep_op;   /* the first-time note was read; what is under way */
static charm_action_t button;
static uint32_t touched;

static struct {
    unsigned char level[BINS], busy[WIFI_CHANNELS];
} sweep;
static float hold[BINS], top;   /* each level's falling peak, and the scale's end, in dB */
static int held[BINS];          /* the frames left before it falls */

static struct {
    int bin, following, dragging;   /* following the strongest signal */
    int line, frequency, channel, level, paused;
} marker;
static int trace[2], series[2];
static struct {
    int canvas[2], front, shown, height;   /* the upper canvas, and how many of its rows show */
} water;
static unsigned short colors[256];
static struct {
    int title, about, bar[WIFI_CHANNELS], percent[WIFI_CHANNELS], frames;
    float busy[WIFI_CHANNELS];
} channels;
static struct {
    int frequency, channel, level, now, best, strongest_label;
    float strongest;
} find;

/* ---- Small helpers ---- */

static char *digits(char *out, int n)
{
    if (n >= 10) out = digits(out, n / 10);
    *out++ = (char)('0' + n % 10);
    *out = 0;
    return out;
}

static char *append(char *out, const char *s)
{
    while (*s) *out++ = *s++;
    *out = 0;
    return out;
}

static void show_number(int label, const char *before, int n, const char *after)
{
    char text[48];
    append(digits(append(text, before), n), after);
    ui_set_text(label, P_TEXT, text);
}

/* A box from the top left corner, in dp, that lets touches through. */
static int box(int parent, int x, int y, int width, int height, int color)
{
    int o = ui_create(W_OBJ, parent);
    ui_set(o, P_WIDTH, charm_px(width));
    ui_set(o, P_HEIGHT, charm_px(height));
    ui_set(o, P_RADIUS, 0);
    ui_set(o, P_PAD_ALL, 0);
    ui_set(o, P_BG_COLOR, color);
    ui_set(o, P_CLICKABLE, 0);
    ui_set(o, P_SCROLLABLE, 0);
    ui_align(o, ALIGN_TOP_LEFT, charm_px(x), charm_px(y));
    return o;
}

static int text(int parent, int font, int color, int align, int x, int y, int width)
{
    int l = ui_create(W_LABEL, parent);
    ui_set(l, P_TEXT_FONT, font);
    ui_set(l, P_TEXT_COLOR, color);
    ui_set(l, P_TEXT_ALIGN, align);
    ui_set(l, P_WIDTH, charm_px(width));
    ui_align(l, ALIGN_TOP_LEFT, charm_px(x), charm_px(y));
    ui_set_text(l, P_TEXT, "");
    return l;
}

static int bin_mhz(int bin) { return (FIRST_KHZ + bin * (BIN_HZ / 100) / 10 + 500) / 1000; }
static int channel_mhz(int channel) { return 2407 + 5 * channel; }
static int channel_x(int channel) { return (channel_mhz(channel) * 1000 - FIRST_KHZ) * 10 / (BIN_HZ / 100); }

static int bin_channel(int bin)
{
    int channel = (bin_mhz(bin) - 2407 + 2) / 5;
    return channel < 1 ? 1 : channel > WIFI_CHANNELS ? WIFI_CHANNELS : channel;
}

/* ---- Live ---- */

/* The usual waterfall: black, blue, light blue, yellow, red, white. */
static void make_colors(void)
{
    static const struct { short at, r, g, b; } STOPS[] = {
        { 0, 0, 0, 0 }, { 60, 0, 0, 150 }, { 115, 30, 140, 255 }, { 165, 255, 230, 0 }, { 225, 255, 30, 0 }, { 255, 255, 255, 255 },
    };
    for (int i = 0, s = 0; i < 256; i++) {
        if (i > STOPS[s + 1].at) s++;
        int along = i - STOPS[s].at, span = STOPS[s + 1].at - STOPS[s].at;
        int r = STOPS[s].r + (STOPS[s + 1].r - STOPS[s].r) * along / span;
        int g = STOPS[s].g + (STOPS[s + 1].g - STOPS[s].g) * along / span;
        int b = STOPS[s].b + (STOPS[s + 1].b - STOPS[s].b) * along / span;
        colors[i] = (unsigned short)(r >> 3 << 11 | g >> 2 << 5 | b >> 3);
    }
}

static void place_waterfall(void)
{
    ui_set(water.canvas[water.front], P_Y, water.shown - water.height);
    ui_set(water.canvas[!water.front], P_Y, water.shown);
}

/* One more row at the top: the two canvases move down a pixel, and take turns above. */
static void pour(void)
{
    static unsigned short row[BINS * 4];
    int wide = charm_px(1);
    for (int i = 0, x = 0; i < BINS; i++) {
        int shade = (int)(sweep.level[i] * 255 / top);
        unsigned short color = colors[shade > 255 ? 255 : shade];
        for (int k = 0; k < wide; k++) row[x++] = color;
    }
    if (water.shown == water.height) water.shown = 0, water.front = !water.front;
    water.shown++;
    cv_pixels(water.canvas[water.front], 0, water.height - water.shown, BINS * wide, 1, row, BINS * wide * 2);
    place_waterfall();
}

static void draw_trace(void)
{
    static int values[2][BINS];
    int high = charm_px(TRACE);
    for (int i = 0; i < BINS; i++) {
        values[0][i] = (int)(hold[i] * high / top);
        values[1][i] = (int)(sweep.level[i] * high / top);
    }
    for (int i = 0; i < 2; i++) ui_chart_set(trace[i], series[i], values[i], sizeof values[i]);
}

/* The trace is bars without gaps: a filled shape. The falling peaks are the same behind it. */
static void make_trace(int i, int color)
{
    int chart = ui_create(W_CHART, pages[LIVE]);
    ui_set(chart, P_WIDTH, charm_px(BINS));
    ui_set(chart, P_HEIGHT, charm_px(TRACE));
    ui_set(chart, P_BG_OPA, 0);
    ui_set(chart, P_BORDER_WIDTH, 0);
    ui_set(chart, P_RADIUS, 0);
    ui_set(chart, P_PAD_ALL, 0);
    ui_set(chart, P_PAD_COLUMN, 0);
    ui_set(chart, P_CLICKABLE, 0);
    ui_set(chart, P_CHART_TYPE, CHART_BAR);
    ui_set(chart, P_POINT_COUNT, BINS);
    ui_set(chart, P_MAX_VALUE, charm_px(TRACE));
    ui_set(chart, P_HOR_DIV_LINES, 0);
    ui_set(chart, P_VER_DIV_LINES, 0);
    ui_style(chart, PART_ITEMS, P_RADIUS, 0);
    ui_align(chart, ALIGN_TOP_LEFT, 0, charm_px(TRACE_TOP));
    trace[i] = chart;
    series[i] = ui_chart_series(chart, color);
}

static void make_live(void)
{
    int live = pages[LIVE];
    marker.frequency = text(live, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_LEFT, SIDE, 11, 120);
    marker.level = text(live, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_RIGHT, BINS - SIDE - 70, 11, 70);
    marker.channel = text(live, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE, 33, 150);
    marker.paused = text(live, FONT_BODY, MUSE_CHARM_PRIMARY, TEXT_ALIGN_RIGHT, BINS - SIDE - 56, 33, 56);
    make_trace(0, MUSE_CHARM_PRIMARY_CONTAINER);
    make_trace(1, SIGNAL);
    for (int c = 1; c <= WIFI_CHANNELS; c++) {
        if (c % 5 != 1) {
            box(live, channel_x(c), TRACE_TOP + TRACE + 2, 1, 4, MUSE_CHARM_OUTLINE);
            continue;
        }
        ui_set_text(text(live, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, channel_x(c) - 15, TRACE_TOP + TRACE, 30),
                    P_TEXT, c == 1 ? "1" : c == 6 ? "6" : "11");
    }
    int window = box(live, 0, WATER_TOP, BINS, WATER, MUSE_CHARM_BACKGROUND);
    water.height = charm_px(WATER);
    for (int i = 0; i < 2; i++) {
        water.canvas[i] = ui_create(W_CANVAS, window);
        ui_set(water.canvas[i], P_WIDTH, charm_px(BINS));
        ui_set(water.canvas[i], P_HEIGHT, water.height);
        ui_set(water.canvas[i], P_CLICKABLE, 0);
    }
    place_waterfall();
    int age = text(window, FONT_BODY, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, BINS - 34, 5 * FPS / charm_px(1) - 8, 28);
    ui_set(age, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    ui_set(age, P_BG_OPA, 160);
    ui_set(age, P_RADIUS, charm_px(4));
    ui_set_text(age, P_TEXT, "5 s");
    marker.line = box(live, 0, MARKER_TOP, HANDLE, WATER_TOP + WATER - MARKER_TOP, MUSE_CHARM_BACKGROUND);
    ui_set(marker.line, P_BG_OPA, 0);
    box(marker.line, HANDLE / 2, 0, 1, WATER_TOP + WATER - MARKER_TOP, MUSE_CHARM_ON_BACKGROUND);
    ui_set(box(marker.line, 0, 0, HANDLE, HANDLE, MUSE_CHARM_ON_BACKGROUND), P_RADIUS, RADIUS_CIRCLE);
}

/* ---- Channels ---- */

static void make_channels(void)
{
    channels.title = text(pages[CHANNELS], FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_LEFT, SIDE, 11, BINS - 2 * SIDE);
    channels.about = text(pages[CHANNELS], FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE, 56, BINS - 2 * SIDE);
    for (int i = 0; i < WIFI_CHANNELS; i++) {
        int x = SIDE + i * BAR_PITCH, middle = x + BAR_PITCH / 2;
        channels.bar[i] = box(pages[CHANNELS], x + 2, 0, BAR_PITCH - 4, 0, QUIET);
        ui_set(channels.bar[i], P_RADIUS, charm_px(2));
        if (i % 5) continue;
        int number = text(pages[CHANNELS], FONT_BODY, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, middle - 20, BAR_TOP + BARS + 4, 40);
        show_number(number, "", i + 1, "");
        channels.percent[i] = text(pages[CHANNELS], FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, middle - 20, BAR_TOP + BARS + 20, 40);
    }
}

static void draw_channels(void)
{
    int percent[WIFI_CHANNELS], least = 100, ready = channels.frames >= LISTEN_FRAMES;
    for (int i = 0; i < WIFI_CHANNELS; i++) percent[i] = (int)(channels.busy[i] + 0.5f);
    for (int i = 0; i < WIFI_CHANNELS; i += 5) if (percent[i] < least) least = percent[i];
    int clear[3], count = 0;
    for (int i = 0; i < WIFI_CHANNELS; i++) {
        int high = percent[i] * BARS / 100, best = ready && i % 5 == 0 && percent[i] <= least + 5;   /* closer than it can tell */
        if (best) clear[count++] = i + 1;
        if (high < 2) high = 2;
        ui_set(channels.bar[i], P_HEIGHT, charm_px(high));
        ui_set(channels.bar[i], P_Y, charm_px(BAR_TOP + BARS - high));
        ui_set(channels.bar[i], P_BG_COLOR, best ? MUSE_CHARM_PRIMARY : QUIET);
        if (i % 5 == 0) show_number(channels.percent[i], "", percent[i], "%");
    }
    if (!ready) ui_set_text(channels.title, P_TEXT, "Listening...");
    else if (count == 3) ui_set_text(channels.title, P_TEXT, "Channels 1, 6 and 11\nare equally clear");
    else if (count == 1) show_number(channels.title, "Channel ", clear[0], "\nis the clearest");
    else {
        char both[48];
        append(digits(append(digits(append(both, "Channels "), clear[0]), " and "), clear[1]), "\nare the clearest");
        ui_set_text(channels.title, P_TEXT, both);
    }
}

/* ---- Find ---- */

static int gauge(int color, int track)
{
    int arc = ui_create(W_ARC, pages[FIND]);
    ui_set(arc, P_WIDTH, charm_px(220));
    ui_set(arc, P_HEIGHT, charm_px(220));
    ui_set(arc, P_CLICKABLE, 0);
    ui_set(arc, P_ROTATION, 135);
    ui_set(arc, P_BG_START_ANGLE, 0);
    ui_set(arc, P_BG_END_ANGLE, 270);
    ui_set(arc, P_MAX_VALUE, 700);
    ui_set(arc, P_ARC_COLOR, MUSE_CHARM_SURFACE);
    ui_set(arc, P_ARC_OPA, track ? 255 : 0);
    ui_set(arc, P_ARC_WIDTH, charm_px(10));
    ui_style(arc, PART_INDICATOR, P_ARC_WIDTH, charm_px(10));
    ui_style(arc, PART_INDICATOR, P_ARC_COLOR, color);
    ui_style(arc, PART_KNOB, P_OPA, 0);
    ui_align(arc, ALIGN_TOP_LEFT, charm_px(10), charm_px(10));
    return arc;
}

static void make_find(void)
{
    int parent = pages[FIND];
    find.best = gauge(QUIET, 1);
    find.now = gauge(MUSE_CHARM_PRIMARY, 0);
    find.frequency = text(parent, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, 40, 46, 160);
    find.channel = text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, 40, 68, 160);
    find.level = text(parent, FONT_DISPLAY, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, 40, 98, 160);
    ui_set_text(text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, 40, 136, 160), P_TEXT, "dB above noise");
    find.strongest_label = text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, 40, 190, 160);
}

static void draw_find(void)
{
    if (find.strongest < hold[marker.bin]) find.strongest = hold[marker.bin];
    ui_set(find.now, P_VALUE, (int)(hold[marker.bin] * 10));
    ui_set(find.best, P_VALUE, (int)(find.strongest * 10));
}

/* ---- The marker and the numbers ---- */

static void draw_marker(void)
{
    ui_set(marker.line, P_X, charm_px(marker.bin - HANDLE / 2));
}

static void draw_numbers(void)
{
    int level = (int)(hold[marker.bin] + 0.5f), channel = bin_channel(marker.bin);
    show_number(marker.frequency, "", bin_mhz(marker.bin), " MHz");
    show_number(marker.level, "", level, " dB");
    show_number(marker.channel, marker.following ? "Strongest, Wi-Fi " : "Wi-Fi channel ", channel, "");
    show_number(find.frequency, "", bin_mhz(marker.bin), " MHz");
    show_number(find.channel, "Wi-Fi channel ", channel, "");
    show_number(find.level, "", level, "");
    show_number(find.strongest_label, "Strongest ", (int)(find.strongest + 0.5f), " dB");
}

static void move_marker(int bin)
{
    marker.bin = bin < 0 ? 0 : bin >= BINS ? BINS - 1 : bin;
    find.strongest = 0;
    draw_marker();
    draw_numbers();
}

/* To the middle of the strongest signal: it is as wide as what is within 6 dB of its peak. */
static void follow(void)
{
    int best = 0;
    for (int i = 0; i < BINS; i++) if (hold[i] > hold[best]) best = i;
    int from = best, to = best;
    while (from > 0 && hold[from - 1] > hold[best] - 6) from--;
    while (to < BINS - 1 && hold[to + 1] > hold[best] - 6) to++;
    marker.bin = (from + to) / 2;
    draw_marker();
}

/* ---- What comes in ---- */

static void take_sweep(void)
{
    float loudest = 24;
    for (int i = 0; i < BINS; i++) {
        if (sweep.level[i] >= hold[i]) hold[i] = sweep.level[i], held[i] = HOLD_FRAMES;
        else if (held[i]) held[i]--;
        else hold[i] = hold[i] > 1 ? hold[i] - 1 : 0;
        if (loudest < hold[i]) loudest = hold[i];
    }
    loudest += 6;   /* room above it */
    top = top * 0.98f < loudest ? loudest : top * 0.98f;
    if (channels.frames < LISTEN_FRAMES) channels.frames++;
    for (int i = 0; i < WIFI_CHANNELS; i++) channels.busy[i] += (sweep.busy[i] - channels.busy[i]) / channels.frames;
    pour();
    if (marker.following) follow();
    if (page == LIVE) draw_trace();
    if (page == FIND) draw_find();
}

/* ---- Moving around ---- */

static void show_message(const char *message, const char *action)
{
    ui_clean(UI_ROOT);
    page = NONE;
    int l = charm_label(UI_ROOT, FONT_BODY, 0);
    ui_set(l, P_WIDTH, charm_px(180));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set_text(l, P_TEXT, message);
    ui_align(l, ALIGN_CENTER, 0, charm_px(action ? -36 : 0));
    button.button = 0;
    if (!action) return;
    button = charm_action(0, 62, 180, 1);
    ui_set_text(button.label, P_TEXT, action);
}

static void set_paused(int on)
{
    paused = on;
    ui_set_text(marker.paused, P_TEXT, on ? "Paused" : "");
    ui_set_text(channels.about, P_TEXT, on ? "Paused" : "Share of time in use");
    sys_frame_rate(on || asleep ? 0 : FPS);
}

static void show_page(int next)
{
    page = next;
    for (int i = 0; i < PAGES; i++) ui_set(pages[i], P_HIDDEN, i != page);
    if (page == FIND) {   /* one signal to walk to, live: its button does something else */
        set_paused(0);
        marker.following = 0;
        find.strongest = 0;
        draw_find();
    }
    draw_trace();   /* a pause may hold what came in meanwhile */
    draw_channels();
    draw_numbers();
}

static void show_pages(void)
{
    ui_clean(UI_ROOT);
    make_colors();
    for (int i = 0; i < PAGES; i++) pages[i] = box(UI_ROOT, 0, 0, BINS, BINS, MUSE_CHARM_BACKGROUND);
    make_live();
    make_channels();
    make_find();
    for (int i = 0; i < PAGES; i++) charm_page_dots(pages[i], PAGES, i);
    top = 30;
    marker.bin = BINS / 2;
    marker.following = 1;
    sys_keep_awake(1);
    set_paused(0);
    show_page(LIVE);
}

static void fail(void)
{
    state = FAILED;
    show_message("The radio isn't responding", "Try Again");
}

static void start(void)
{
    show_message("Opening Spectrum...", 0);
    if (dev_call(device, START, 0, 0, "") < 0) fail();   /* or the gadget restarts */
}

static void open(void)
{
    gadget_reading_t now;
    state = dev_read(device, &now, sizeof now) > 0 ? (int)now.v[0] : FAILED;
    if (state == RUNNING) show_pages();
    else if (state == IN_CALL) show_message("End your call first", "Try Again");
    else if (state == TIMER_RUNS) show_message("Stop the timer first", "Try Again");
    else if (state == MUSIC_PLAYS) show_message("Stop the music first", "Try Again");
    else if (state == NOTE_WAITS) show_message("Connect your phone to send your voice note first", "Try Again");
    else if (state == UPDATING) show_message("Wait for the update to finish", "Try Again");
    else if (state == FAILED) fail();
    else if (seen) start();
    else show_message("Spectrum takes your charm offline. Muse, Bluetooth and Wi-Fi come back when you close it.", "Open");
}

/* A message's button. */
static void agree(void)
{
    if (state == OFF) {   /* only the note waits to be read here */
        seen = 1;
        save_op = state_local_save(&seen, sizeof seen);
        if (save_op < 0) start();   /* else once it is kept */
    } else if (state == FAILED) {
        start();
    } else {
        open();
    }
}

static void back(void)
{
    if (page > LIVE) show_page(page - 1);
    else sys_exit();
}

/* A tap places the marker, and one on the frequency lets it follow again. A drag from its upper part, by the trace, moves it:
 * lower down, swipes change the page. */
static void touch(int type, int x, int y)
{
    static int down_x, down_y, moved;
    x /= charm_px(1);
    y /= charm_px(1);
    if (type == EV_TOUCH_DOWN) {
        int off = x - marker.bin;
        down_x = x, down_y = y, moved = 0;
        marker.dragging = page == LIVE && y >= MARKER_TOP && y < WATER_TOP && off > -24 && off < 24;
        return;
    }
    if (x - down_x > 6 || down_x - x > 6 || y - down_y > 6 || down_y - y > 6) moved = 1;
    if (page != LIVE) return;
    if (marker.dragging && moved) {
        marker.following = 0;
        move_marker(x);
    } else if (type == EV_TOUCH_UP && !moved) {
        marker.following = y < MARKER_TOP;
        if (marker.following) follow(), draw_numbers();
        else move_marker(x);
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
    device = dev_find("spectrum");
    touched = sys_millis();
    sys_timer(TICK, TICK_MS, 1);
    load_op = state_local_load(&seen, sizeof seen);
    if (load_op < 0) open();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int up = charm_button_up(type, a, b);
    if (type == EV_BUTTON || type == EV_TOUCH_DOWN || type == EV_UI) touched = sys_millis();
    if (up == BUTTON_SECONDARY) {
        back();
    } else if (up == BUTTON_PRIMARY) {
        if (page == FIND) find.strongest = 0, draw_find(), draw_numbers();
        else if (page != NONE) set_paused(!paused);
    } else if (type == EV_TIMER) {
        if ((state == RUNNING || state == FAILED) && sys_millis() - touched >= IDLE_MS) sys_exit();   /* back online */
        else if (page != NONE && !paused && !asleep) page == CHANNELS ? draw_channels() : draw_numbers();
    } else if (type == EV_DONE && a == load_op) {
        load_op = 0;
        if (b != sizeof seen) seen = 0;
        open();
    } else if (type == EV_DONE && a == save_op) {
        save_op = 0;
        start();
    } else if (type == EV_DONE && a == sweep_op) {
        sweep_op = 0;
        if (b < 0 && page != NONE) fail();
        else if (b == sizeof sweep && page != NONE && !paused) take_sweep();
    } else if (type == EV_SCREEN) {
        asleep = a != 1;
        if (page != NONE) set_paused(paused);
    } else if (type == EV_UI && b == UI_CLICKED && a == button.button) {
        agree();
    } else if (type >= EV_TOUCH_DOWN && type <= EV_TOUCH_UP) {
        if (page != NONE) touch(type, a, b);
    } else if (type == EV_GESTURE && !marker.dragging) {
        if (a == GESTURE_RIGHT) back();
        else if (a == GESTURE_LEFT && page != NONE && page < FIND) show_page(page + 1);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (page != NONE && !paused && !sweep_op) sweep_op = file_read("/spectrum/sweep", 0, &sweep, sizeof sweep);
    if (sweep_op < 0) sweep_op = 0;
}
