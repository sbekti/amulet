/* The 2.4 GHz band, live. The gadget listens (its "spectrum" device), which takes a restart and its radio: it is offline until this closes. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.11\",\"name\":\"spectrum\",\"title\":\"Spectrum\",\"icon\":\"chart\",\"color\":\"blue\","
                "\"description\":\"See Wi-Fi, Bluetooth and microwaves on the air.\",\"requires\":[\"spectrum\"]}");

/* The spectrum device's state, and its action. */
enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING };
enum { START };
/* Pages, in the order they are swiped through. */
enum { NONE = -1, LIVE, DENSITY, CHANNELS, PAGES };
/* A level is 1 dp wide: 312.5 kHz, from 2404.5 MHz. */
enum { BINS = 240, WIFI = 13, ZIGBEE = 16, DENSITY_DB = 60, FIRST_KHZ = 2404500, BIN_HZ = 312500 };
enum { FPS = 30, HOLD_MS = 1000, FALL_DB = 20 /* a second */, LISTEN_MS = 10 * 1000, IDLE_MS = 5 * 60 * 1000, TICK = 1, TICK_MS = 500 };
/* In dp. */
enum { SIDE = 16, PLOT_TOP = 52, PLOT = 176, HANDLE = 10 };
enum { TRACE = 80, WATER_TOP = 98, WATER = 78, AXIS_TOP = PLOT_TOP + TRACE + 1 };   /* on Live */
enum { MAP_TOP = 6, MAP = 135 };                                                     /* the density */
enum { BASE = 113, NUMBERS_TOP = PLOT_TOP + BASE + 2, SWITCH_X = 166, SWITCH_Y = 5, SWITCH_WIDTH = 60, SWITCH_HEIGHT = 24 };   /* Channels */
enum { ROWS = WATER * 2, ROW_MS = 10 * 1000 / ROWS };
enum { SIGNAL = 0xa48fd6, SHADE = 0x3d315e, QUIET = 0x6f5aa8 };

static int32_t device;
static int state, starting, page = NONE, pages[PAGES], paused, asleep;
static int seen, load_op, save_op, sweep_op, density_op, ssids_op;   /* the first-time note was read; what is under way */
static charm_action_t button;
static uint32_t touched, swept;
static int swiped;   /* since a button was pressed */

static struct {
    unsigned char level[BINS], average[BINS], wifi[WIFI], zigbee[ZIGBEE];
} sweep;
static float hold[BINS], average[BINS], top;   /* each level's falling peak and its average, and the scale's end, in dB */
static uint32_t held[BINS];                    /* when it was at its peak */

static struct {
    int trace, bin, shown, following, dragging;   /* where it is, and where its line is; following the strongest signal */
    int line, frequency, what, level, paused;
} marker;
static struct {
    int plot;
    unsigned char row[2 * ROWS][BINS], next[BINS];   /* a ring, twice over, so that ROWS from `first`, the newest, are in one piece */
    int first;
    uint32_t at;
    unsigned short colors[256];
} water;
static struct {
    int plot;
    unsigned char map[DENSITY_DB][BINS];
    unsigned short colors[256];
    int paused;
} density;
static unsigned short palette[256];
static int scale[2], line[2];   /* Live's 20 and 40 dB */

typedef struct { signed char rssi; unsigned char channel; char name[33]; } ssid_t;
static struct {
    ssid_t ssid[24];   /* the strongest first */
    int ssids, zigbee, usage;      /* how many; which radio; which picture of Wi-Fi */
    int picked[2];                 /* a tapped channel for each radio, else 0: the best one */
    float busy[WIFI + ZIGBEE];
    uint32_t heard_ms;
    int canvas, title, about, number[4], chip, chosen, picture;
    charm_action_t radio[2];
} channels;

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

/* Small words on a plot. */
static int tag(int parent, int x, int y, int width, const char *words)
{
    int l = text(parent, FONT_SMALL, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_CENTER, x, y, width);
    ui_set(l, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    ui_set(l, P_BG_OPA, 165);
    ui_set(l, P_RADIUS, charm_px(4));
    ui_set_text(l, P_TEXT, words);
    return l;
}

static int place(int o, int x, int y, int width, int height)
{
    ui_set(o, P_WIDTH, charm_px(width));
    ui_set(o, P_HEIGHT, charm_px(height));
    ui_set(o, P_CLICKABLE, 0);
    ui_align(o, ALIGN_TOP_LEFT, charm_px(x), charm_px(y));
    return o;
}

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }
static int bin_mhz(int bin) { return (FIRST_KHZ + bin * (BIN_HZ / 100) / 10 + 500) / 1000; }
static int wifi_mhz(int channel) { return 2407 + 5 * channel; }
static int mhz_bin(int mhz) { return (mhz * 1000 - FIRST_KHZ) * 10 / (BIN_HZ / 100); }

/* ---- Colors ---- */

/* The usual waterfall: black, blue, light blue, yellow, red, white. */
static void make_palette(void)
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
        palette[i] = (unsigned short)(r >> 3 << 11 | g >> 2 << 5 | b >> 3);
    }
    for (int i = 0; i < 256; i++) density.colors[i] = i ? palette[least(40 + i * 3 / 2, 236)] : 0;   /* what was there once is seen, too */
}

/* The scale's end, and with it a color for each level. */
static void set_top(float db)
{
    top = db;
    for (int i = 0; i < 256; i++) water.colors[i] = palette[least((int)(i * 255 / top), 255)];
    for (int i = 0; i < 2; i++) {
        int y = charm_px(PLOT_TOP + TRACE) - (int)((i + 1) * 20 * charm_px(TRACE) / top);
        ui_set(line[i], P_Y, y);
        ui_set(scale[i], P_Y, y - charm_px(7));
    }
}

/* ---- Live ---- */

static void draw_trace(void)
{
    enum { PEAK, UNDER, USUAL, LAYERS };
    static const int COLORS[1 + LAYERS] = { MUSE_CHARM_BACKGROUND, MUSE_CHARM_PRIMARY, SHADE, SIGNAL };
    static unsigned short bars[LAYERS][BINS];
    float each = charm_px(TRACE) / top;
    for (int i = 0; i < BINS; i++) {
        bars[PEAK][i] = (unsigned short)(hold[i] * each);
        bars[USUAL][i] = (unsigned short)(average[i] * each);
    }
    for (int i = 0; i < BINS; i++) {   /* what the line around the peaks leaves */
        int low = least(bars[PEAK][i], least(bars[PEAK][most(i - 1, 0)], bars[PEAK][least(i + 1, BINS - 1)]));
        bars[UNDER][i] = (unsigned short)most(low - 2, 0);
    }
    ui_plot_bars(marker.trace, BINS, bars, sizeof bars, COLORS, sizeof COLORS);
}

static void draw_water(void)
{
    ui_plot_levels(water.plot, BINS, water.row[water.first], ROWS * BINS, water.colors, sizeof water.colors);
}

/* A row holds the most of what came in during its time. */
static int pour(uint32_t now)
{
    for (int i = 0; i < BINS; i++) if (water.next[i] < sweep.level[i]) water.next[i] = sweep.level[i];
    if (now - water.at < ROW_MS) return 0;
    water.at = now - water.at < 2 * ROW_MS ? water.at + ROW_MS : now;
    water.first = (water.first + ROWS - 1) % ROWS;
    for (int i = 0; i < BINS; i++) water.row[water.first][i] = water.row[water.first + ROWS][i] = water.next[i], water.next[i] = 0;
    return 1;
}

static void make_axis(int parent, int y)
{
    for (int c = 1; c <= WIFI; c++) {
        int x = mhz_bin(wifi_mhz(c));
        if (c % 5 != 1) box(parent, x, y + 5, 1, 4, MUSE_CHARM_OUTLINE);
        else show_number(text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, x - 15, y, 30), "", c, "");
    }
}

static void make_live(void)
{
    int live = pages[LIVE];
    marker.frequency = text(live, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_LEFT, SIDE, 8, 120);
    marker.level = text(live, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_RIGHT, BINS - SIDE - 70, 8, 70);
    marker.what = text(live, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE, 31, 130);
    marker.paused = text(live, FONT_BODY, MUSE_CHARM_PRIMARY, TEXT_ALIGN_RIGHT, BINS - SIDE - 56, 31, 56);
    marker.trace = place(ui_create(W_PLOT, live), 0, PLOT_TOP, BINS, TRACE);
    water.plot = place(ui_create(W_PLOT, live), 0, PLOT_TOP + WATER_TOP, BINS, WATER);
    make_axis(live, AXIS_TOP);
    for (int i = 0; i < 2; i++) {
        line[i] = box(live, 0, 0, BINS, 1, MUSE_CHARM_ON_BACKGROUND);
        ui_set(line[i], P_HEIGHT, 1);
        ui_set(line[i], P_BG_OPA, 50);
    }
    for (int i = 0; i < 2; i++) scale[i] = tag(live, BINS - 42, 0, 38, i ? "40 dB" : "20 dB");
    tag(live, BINS - 54, PLOT_TOP + WATER_TOP + WATER - 17, 50, "10 s ago");
    marker.line = box(live, 0, PLOT_TOP - HANDLE / 2, HANDLE, PLOT + HANDLE / 2, MUSE_CHARM_BACKGROUND);
    ui_set(marker.line, P_BG_OPA, 0);
    box(marker.line, HANDLE / 2, 0, 1, PLOT + HANDLE / 2, MUSE_CHARM_ON_BACKGROUND);
    ui_set(box(marker.line, 0, 0, HANDLE, HANDLE, MUSE_CHARM_ON_BACKGROUND), P_RADIUS, RADIUS_CIRCLE);
}

/* ---- Density ---- */

static void draw_density(void)
{
    ui_plot_levels(density.plot, BINS, density.map, sizeof density.map, density.colors, sizeof density.colors);
}

static void make_density(void)
{
    static unsigned char along[100];
    int parent = pages[DENSITY];
    ui_set_text(text(parent, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_LEFT, SIDE, 8, 120), P_TEXT, "Density");
    density.paused = text(parent, FONT_BODY, MUSE_CHARM_PRIMARY, TEXT_ALIGN_RIGHT, BINS - SIDE - 56, 13, 56);
    ui_set_text(text(parent, FONT_SMALL, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE, 35, 30), P_TEXT, "Rare");
    ui_set_text(text(parent, FONT_SMALL, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE + 114, 35, 40), P_TEXT, "Often");
    density.plot = place(ui_create(W_PLOT, parent), 0, PLOT_TOP + MAP_TOP, BINS, MAP);
    int key = place(ui_create(W_PLOT, parent), SIDE + 32, 39, 75, 6);
    for (int i = 0; i < 100; i++) along[i] = (unsigned char)(1 + i * 13 / 10);
    ui_plot_levels(key, 100, along, sizeof along, density.colors, sizeof density.colors);
    make_axis(parent, PLOT_TOP + MAP_TOP + MAP + 4);
    for (int db = 20; db <= 40; db += 20) tag(parent, BINS - 42, PLOT_TOP + MAP_TOP + MAP - 7 - db * MAP / DENSITY_DB, 38, db == 20 ? "20 dB" : "40 dB");
}

/* ---- Channels ---- */

/* All of the band, 2400 to 2484 MHz, between margins of 8 dp: in pixels. */
static int band_x(int khz) { return charm_px(8) + (khz - 2400000) / 100 * charm_px(BINS - 16) / 840; }
static int count(void) { return channels.zigbee ? ZIGBEE : WIFI; }
static int name(int i) { return i + (channels.zigbee ? 11 : 1); }
static int khz(int i) { return channels.zigbee ? 2405000 + 5000 * i : 2412000 + 5000 * i; }
static int busy(int i) { return (int)(channels.busy[channels.zigbee ? WIFI + i : i] + 0.5f); }

/* The clearest of the channels that don't overlap (1, 6 and 11), or that lie between those (15, 20 and 25). Closer than it can tell, the first stays. */
static int best(void)
{
    static const signed char OF[2][3] = { { 10, 5, 0 }, { 14, 9, 4 } };
    int found = OF[channels.zigbee][0];
    for (int i = 1; i < 3; i++) if (busy(OF[channels.zigbee][i]) < busy(found) - 5) found = OF[channels.zigbee][i];
    return found;
}

/* The channel it shows: the picked one, else the best, once it has listened long enough to tell. Else -1. */
static int chosen(void)
{
    int picked = channels.picked[channels.zigbee];
    return picked ? picked - 1 : channels.heard_ms >= LISTEN_MS ? best() : -1;
}

/* A network over the 22 MHz it takes: flat over the 16.6 MHz it fills. */
static void draw_ssid(const ssid_t *n, int color, int width, int opa)
{
    int middle = (2407 + 5 * n->channel) * 1000, base = charm_px(BASE), y = base - most(n->rssi + 95, 4) * charm_px(BASE - 6) / 70;
    int a = band_x(middle - 11000), b = band_x(middle - 8300), c = band_x(middle + 8300), d = band_x(middle + 11000);
    if (y < charm_px(4)) y = charm_px(4);
    if (opa) {
        cv_opa(channels.canvas, opa);
        cv_rect(channels.canvas, b, y, c - b, base - y, 0, color);
        cv_triangle(channels.canvas, a, base, b, y, b, base, color);
        cv_triangle(channels.canvas, c, base, c, y, d, base, color);
        cv_opa(channels.canvas, 255);
    }
    cv_line(channels.canvas, a, base, b, y, width, color);
    cv_line(channels.canvas, b, y, c, y, width, color);
    cv_line(channels.canvas, c, y, d, base, width, color);
}

static void draw_ssids(int channel)
{
    for (int pass = 0; pass < 3; pass++) {   /* gray, then what overlaps, then the channel's own */
        for (int i = 0; i < channels.ssids; i++) {
            const ssid_t *n = &channels.ssid[i];
            int apart = n->channel - channel, kind = channels.zigbee || !channel ? 0 : !apart ? 2 : apart > -5 && apart < 5;
            if (kind != pass) continue;
            if (kind == 2) draw_ssid(n, MUSE_CHARM_PRIMARY, 3, 70);
            else if (kind) draw_ssid(n, MUSE_CHARM_ERROR, 3, 40);
            else draw_ssid(n, 0x7d7787, 2, 0);
        }
    }
}

static void draw_bars(int lit)
{
    int wide = charm_px(channels.zigbee ? 6 : 10), base = charm_px(BASE);
    for (int i = 0; i < count(); i++) {
        int high = most(busy(i) * charm_px(BASE - 20) / 100, 4), x = band_x(khz(i)) - wide / 2;
        cv_rect(channels.canvas, x, base - high, wide, high, 0, i == lit ? MUSE_CHARM_PRIMARY : channels.zigbee ? SIGNAL : QUIET);
    }
}

/* The switch between the pictures: a network's shape, or bars. */
static void draw_picture(void)
{
    int c = channels.picture, h = charm_px(SWITCH_HEIGHT), half = charm_px(SWITCH_WIDTH / 2), u = charm_px(1), on = channels.usage;
    int inks[2] = { on ? MUSE_CHARM_ON_SURFACE_VARIANT : MUSE_CHARM_ON_PRIMARY, on ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE_VARIANT };
    cv_fill(c, MUSE_CHARM_BACKGROUND);
    cv_rect(c, 0, 0, 2 * half, h, RADIUS_CIRCLE, MUSE_CHARM_SURFACE);
    cv_rect(c, on * half, 0, half, h, RADIUS_CIRCLE, MUSE_CHARM_PRIMARY);
    cv_line(c, 9 * u, 17 * u, 12 * u, 7 * u, 3, inks[0]);
    cv_line(c, 12 * u, 7 * u, 18 * u, 7 * u, 3, inks[0]);
    cv_line(c, 18 * u, 7 * u, 21 * u, 17 * u, 3, inks[0]);
    for (int i = 0; i < 3; i++) cv_rect(c, half + (9 + i * 5) * u, (7 + i * 3) * u, 3 * u, (11 - i * 3) * u, 2, inks[1]);
}

/* The channel's networks, the strongest first. */
static void name_ssids(int channel)
{
    char names[80], *end = names;
    for (int i = 0; i < channels.ssids; i++) {
        const ssid_t *n = &channels.ssid[i];
        if (n->channel != channel || end - names > 40) continue;
        if (end != names) end = append(end, ", ");
        end = append(end, n->name[0] ? n->name : "Hidden");
    }
    ui_set_text(channels.about, P_TEXT, end == names ? "No SSIDs" : names);
}

static void draw_channels(void)
{
    static const signed char MARKS[2][4] = { { 1, 6, 11, 0 }, { 11, 15, 20, 25 } };
    int lit = chosen(), number = lit < 0 ? 0 : name(lit);
    cv_fill(channels.canvas, MUSE_CHARM_BACKGROUND);
    if (channels.zigbee || !channels.usage) draw_ssids(number);
    if (channels.zigbee || channels.usage) draw_bars(lit);
    cv_rect(channels.canvas, 0, charm_px(BASE), charm_px(BINS), 2, 0, MUSE_CHARM_OUTLINE);
    if (number) show_number(channels.title, channels.picked[channels.zigbee] ? "Channel " : "Use channel ", number, "");
    else ui_set_text(channels.title, P_TEXT, "Listening...");
    if (paused) ui_set_text(channels.about, P_TEXT, "Paused");
    else if (!number) ui_set_text(channels.about, P_TEXT, "Finding the clearest channel");
    else if (channels.zigbee || channels.usage) show_number(channels.about, "Busy ", busy(lit), "% of the time");
    else name_ssids(number);
    for (int i = 0; i < 4; i++) {
        int mark = MARKS[channels.zigbee][i];
        ui_set(channels.number[i], P_HIDDEN, !mark || mark == number);
        show_number(channels.number[i], "", mark, "");
        ui_set(channels.number[i], P_X, band_x(khz(mark - name(0))) - charm_px(15));
    }
    ui_set(channels.chip, P_HIDDEN, !number);
    if (!number) return;
    ui_set(channels.chip, P_X, most(band_x(khz(lit)) - charm_px(14), 0));
    show_number(channels.chosen, "", number, "");
}

static void set_radio(int zigbee)
{
    channels.zigbee = zigbee;
    for (int i = 0; i < 2; i++) {
        ui_set(channels.radio[i].button, P_BG_COLOR, i == zigbee ? MUSE_CHARM_PRIMARY : MUSE_CHARM_SURFACE);
        ui_set(channels.radio[i].label, P_TEXT_COLOR, i == zigbee ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_ON_SURFACE);
    }
    ui_set(channels.picture, P_HIDDEN, zigbee);
}

static void make_channels(void)
{
    int parent = pages[CHANNELS];
    channels.canvas = place(ui_create(W_CANVAS, parent), 0, PLOT_TOP, BINS, BASE + 1);
    channels.title = text(parent, FONT_HEADLINE, MUSE_CHARM_ON_SURFACE, TEXT_ALIGN_LEFT, SIDE, 8, 146);
    channels.about = text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_LEFT, SIDE, 31, BINS - 2 * SIDE);
    ui_set(channels.about, P_HEIGHT, charm_px(18));
    ui_set(channels.about, P_LONG_MODE, LONG_DOTS);
    for (int i = 0; i < 4; i++) channels.number[i] = text(parent, FONT_BODY, MUSE_CHARM_ON_SURFACE_VARIANT, TEXT_ALIGN_CENTER, 0, NUMBERS_TOP, 30);
    channels.chip = box(parent, 0, NUMBERS_TOP - 1, 28, 18, MUSE_CHARM_PRIMARY);
    ui_set(channels.chip, P_RADIUS, RADIUS_CIRCLE);
    channels.chosen = text(channels.chip, FONT_BODY, MUSE_CHARM_ON_PRIMARY, TEXT_ALIGN_CENTER, 0, 2, 28);
    channels.picture = place(ui_create(W_CANVAS, parent), SWITCH_X, SWITCH_Y, SWITCH_WIDTH, SWITCH_HEIGHT);
    for (int i = 0; i < 2; i++) {
        channels.radio[i] = charm_action(0, 0, 86, 0);
        ui_set_parent(channels.radio[i].button, parent);
        ui_set(channels.radio[i].button, P_HEIGHT, charm_px(32));
        ui_align(channels.radio[i].button, ALIGN_TOP_LEFT, charm_px(32 + i * 90), charm_px(191));
        ui_set_text(channels.radio[i].label, P_TEXT, i ? "Zigbee" : "Wi-Fi");
        ui_on(channels.radio[i].button, UI_PRESSED | UI_CLICKED);
    }
    draw_picture();
    set_radio(0);
}

/* ---- The marker and the numbers ---- */

static void draw_marker(void)
{
    if (marker.shown == marker.bin) return;   /* moving it redraws what it was over */
    marker.shown = marker.bin;
    ui_set(marker.line, P_X, charm_px(marker.bin - HANDLE / 2));
}

/* How far a signal's levels within 6 dB of its peak go. */
static void extent(int bin, int *from, int *to)
{
    for (*from = bin; *from > 0 && hold[*from - 1] > hold[bin] - 6;) --*from;
    for (*to = bin; *to < BINS - 1 && hold[*to + 1] > hold[bin] - 6;) ++*to;
}

static void draw_numbers(void)
{
    int from, to, mhz = bin_mhz(marker.bin), channel = (mhz - 2407 + 2) / 5, at = marker.bin;
    for (int i = most(at - 1, 0), end = least(at + 1, BINS - 1); i <= end; i++) if (hold[i] > hold[at]) at = i;   /* Wi-Fi leaves its middle empty */
    extent(at, &from, &to);
    show_number(marker.frequency, "", mhz, " MHz");
    show_number(marker.level, "", (int)(hold[at] + 0.5f), " dB");
    /* A narrow signal where Bluetooth devices announce themselves. */
    if (hold[at] > 9 && to - from < 12 && ((mhz >= 2425 && mhz <= 2427) || mhz >= 2479)) ui_set_text(marker.what, P_TEXT, "Bluetooth");
    else show_number(marker.what, "Wi-Fi channel ", most(least(channel, WIFI), 1), "");
}

static void move_marker(int bin)
{
    marker.bin = most(least(bin, BINS - 1), 0);
    draw_marker();
    draw_numbers();
}

/* To the middle of the strongest signal. */
static void follow(void)
{
    int loudest = 0, from, to;
    for (int i = 0; i < BINS; i++) if (hold[i] > hold[loudest]) loudest = i;
    extent(loudest, &from, &to);
    marker.bin = (from + to) / 2;
    draw_marker();
}

/* ---- What comes in ---- */

static void take_sweep(void)
{
    uint32_t now = sys_millis(), ms = now - swept;
    if (ms > 200) ms = 200;   /* the first, or after a pause */
    swept = now;
    float loudest = 44, fall = FALL_DB * ms / 1000.0f, part = ms / (ms + 400.0f);
    for (int i = 0; i < BINS; i++) {
        if (sweep.level[i] >= hold[i]) hold[i] = sweep.level[i], held[i] = now;
        else if (now - held[i] > HOLD_MS) hold[i] = hold[i] > fall ? hold[i] - fall : 0;
        average[i] += (sweep.average[i] - average[i]) * part;
        if (loudest < hold[i]) loudest = hold[i];
    }
    loudest += 6;   /* room above it */
    float end = top - (top - loudest) * ms / 2500.0f;
    if (end < loudest) end = loudest;
    int rescaled = end > top + 0.25f || end < top - 0.25f, poured = pour(now);
    if (rescaled) set_top(end);
    channels.heard_ms += ms;
    part = ms / (float)least(channels.heard_ms, LISTEN_MS);
    for (int i = 0; i < WIFI; i++) channels.busy[i] += (sweep.wifi[i] - channels.busy[i]) * part;
    for (int i = 0; i < ZIGBEE; i++) channels.busy[WIFI + i] += (sweep.zigbee[i] - channels.busy[WIFI + i]) * part;
    if (marker.following) follow();
    if (page == LIVE) {
        draw_trace();
        if (poured || rescaled) draw_water();
    }
}

/* ---- Moving around ---- */

static void show_message(const char *message, const char *action)
{
    ui_clean(UI_ROOT);
    page = NONE;
    int l = charm_label(UI_ROOT, FONT_BODY, 0);
    ui_set(l, P_WIDTH, charm_px(196));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set_text(l, P_TEXT, message);
    ui_align(l, ALIGN_CENTER, 0, charm_px(action ? -36 : 0));
    button.button = 0;
    if (!action) return;
    button = charm_action(0, 62, 180, 1);
    ui_set_text(button.label, P_TEXT, action);
}

/* What it takes, before the first time. */
static void show_note(void)
{
    show_message("", "Start");
    int title = charm_label(UI_ROOT, FONT_HEADLINE, -68), l = charm_label(UI_ROOT, FONT_BODY, -5);
    ui_set(title, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(title, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set_text(title, P_TEXT, "Go offline\nto listen?");
    ui_set(l, P_WIDTH, charm_px(196));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_set_text(l, P_TEXT, "Muse, Wi-Fi and Bluetooth pause until you close Spectrum.");
}

static void set_paused(int on)
{
    paused = on;
    ui_set_text(marker.paused, P_TEXT, on ? "Paused" : "");
    ui_set_text(density.paused, P_TEXT, on ? "Paused" : "");
    if (page == CHANNELS) draw_channels();
    sys_frame_rate(on || asleep ? 0 : FPS);
}

static void show_page(int next)
{
    page = next;
    for (int i = 0; i < PAGES; i++) ui_set(pages[i], P_HIDDEN, i != page);
    if (page == LIVE) draw_trace(), draw_water(), draw_marker(), draw_numbers();
    if (page == DENSITY) draw_density();
    if (page == CHANNELS) draw_channels();
}

static void show_pages(void)
{
    ui_clean(UI_ROOT);
    make_palette();
    for (int i = 0; i < PAGES; i++) {
        pages[i] = box(UI_ROOT, 0, 0, BINS, BINS, MUSE_CHARM_BACKGROUND);
        ui_set(pages[i], P_BG_OPA, 0);
    }
    make_live();
    make_density();
    make_channels();
    for (int i = 0; i < PAGES; i++) charm_page_dots(pages[i], PAGES, i);
    set_top(50);
    marker.bin = BINS / 2;
    marker.shown = -1;
    marker.following = 1;
    ssids_op = file_read("/spectrum/ssids", 0, channels.ssid, sizeof channels.ssid);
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
    starting = 1;
    show_message("Opening Spectrum...", 0);
    if (dev_call(device, START, 0, 0, "") < 0) fail();   /* or the gadget restarts */
}

static int read_state(void)
{
    gadget_reading_t now;
    return dev_read(device, &now, sizeof now) > 0 ? (int)now.v[0] : FAILED;
}

static void open(void)
{
    starting = 0;
    state = read_state();
    if (state == RUNNING) show_pages();
    else if (state == IN_CALL) show_message("End your call first", "Try Again");
    else if (state == TIMER_RUNS) show_message("Stop the timer first", "Try Again");
    else if (state == MUSIC_PLAYS) show_message("Stop the music first", "Try Again");
    else if (state == NOTE_WAITS) show_message("Connect your phone to send your voice note first", "Try Again");
    else if (state == UPDATING) show_message("Wait for the update to finish", "Try Again");
    else if (state == FAILED) fail();
    else if (seen) start();
    else show_note();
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

/* A tap on Channels: the switch, or the nearest channel. The chosen one again is back to the best. */
static void pick(int x, int y)
{
    if (!channels.zigbee && x >= SWITCH_X - 8 && y < PLOT_TOP - 4) {
        channels.usage = !channels.usage;
        draw_picture();
    } else if (y >= PLOT_TOP && y < NUMBERS_TOP + 20) {
        int near = 0, *picked = &channels.picked[channels.zigbee];
        for (int i = 0, away = 1 << 30; i < count(); i++) {
            int d = band_x(khz(i)) - charm_px(x);
            if (d < 0) d = -d;
            if (d < away) away = d, near = i;
        }
        *picked = *picked == near + 1 ? 0 : near + 1;
    }
    draw_channels();
}

/* On Live a tap places the marker, and one on the frequency lets it follow again. A drag from its upper part, by the trace, moves it:
 * lower down, swipes change the page. */
static void touch(int type, int x, int y)
{
    static int down_x, down_y, moved;
    x /= charm_px(1);
    y /= charm_px(1);
    if (type == EV_TOUCH_DOWN) {
        int off = x - marker.bin;
        down_x = x, down_y = y, moved = 0;
        marker.dragging = page == LIVE && y >= PLOT_TOP - HANDLE && y < PLOT_TOP + WATER_TOP && off > -24 && off < 24;
        return;
    }
    if (x - down_x > 6 || down_x - x > 6 || y - down_y > 6 || down_y - y > 6) moved = 1;
    if (page == CHANNELS && type == EV_TOUCH_UP && !moved) pick(x, y);
    if (page != LIVE) return;
    if (marker.dragging && moved) {
        marker.following = 0;
        move_marker(x);
    } else if (type == EV_TOUCH_UP && !moved) {
        marker.following = y < PLOT_TOP - HANDLE;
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
        if (page != NONE) set_paused(!paused);
    } else if (type == EV_TIMER) {
        if ((state == RUNNING || state == FAILED) && sys_millis() - touched >= IDLE_MS) sys_exit();   /* back online */
        else if (starting && read_state() > FAILED) open();   /* a call began, say, before the restart */
        else if (page == LIVE && !paused && !asleep) draw_numbers();
        else if (page == CHANNELS && !paused && !asleep) draw_channels();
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
    } else if (type == EV_DONE && a == density_op) {
        density_op = 0;
        if (b == sizeof density.map && page == DENSITY && !paused) draw_density();
    } else if (type == EV_DONE && a == ssids_op) {
        ssids_op = 0;
        channels.ssids = b > 0 ? b / (int)sizeof(ssid_t) : 0;
    } else if (type == EV_SCREEN) {
        asleep = a != 1;
        if (page != NONE) set_paused(paused);
    } else if (type == EV_UI && b == UI_CLICKED && a == button.button) {
        agree();
    } else if (type == EV_UI && b == UI_PRESSED) {
        swiped = 0;
    } else if (type == EV_UI && b == UI_CLICKED && page == CHANNELS && !swiped) {
        set_radio(a == channels.radio[1].button);
        draw_channels();
    } else if (type >= EV_TOUCH_DOWN && type <= EV_TOUCH_UP) {
        if (page != NONE) touch(type, a, b);
    } else if (type == EV_GESTURE && !marker.dragging) {
        swiped = 1;
        if (a == GESTURE_RIGHT) back();
        else if (a == GESTURE_LEFT && page != NONE && page < PAGES - 1) show_page(page + 1);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms;
    static int frame;
    if (page == NONE || paused) return;
    if (!sweep_op) sweep_op = file_read("/spectrum/sweep", 0, &sweep, sizeof sweep);
    if (sweep_op < 0) sweep_op = 0;
    if (page == DENSITY && !density_op && ++frame % 3 == 0) density_op = file_read("/spectrum/density", 0, density.map, sizeof density.map);
    if (density_op < 0) density_op = 0;
}
