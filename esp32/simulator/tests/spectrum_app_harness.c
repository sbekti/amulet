/* The Spectrum app (apps/spectrum/spectrum.c) on this LVGL (charm_app_sim.h), with simulated signals
 * through the firmware's own maths. "flow" walks through the app with a finger; any other scene draws one screen to a PPM and answers >ui? on stdin (tools/amulet/test_ui.py). */
#undef NDEBUG
#define CHARM_APP_CANVAS
#include <math.h>

#define CHARM_APP_FRAMES
#include "charm_app_sim.h"
#include "../../tests/spectrum_band.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);

enum { OFF, RUNNING, FAILED, IN_CALL, TIMER_RUNS, MUSIC_PLAYS, NOTE_WAITS, UPDATING };
static int s_state = RUNNING, s_seen, s_starts, s_sweeps;
static bool s_kept_awake, s_saving, s_refuse, s_deaf;
static void *s_seen_into, *s_sweep_into, *s_density_into, *s_ssids_into;

/* ---- The band, through the firmware's signal maths ---- */

static enum { HOME, OVEN, TIED, NOTHING, AIRS } s_air;
static const struct { int channel, db, busy; } NETWORKS[AIRS][3] = {
    [HOME] = { { 1, 24, 60 }, { 6, 38, 80 }, { 11, 18, 10 } },
    [OVEN] = { { 1, 24, 40 }, { 6, 30, 40 } },
    [TIED] = { { 1, 25, 30 }, { 6, 25, 80 }, { 11, 25, 30 } },
};
static muse_spectrum_t s_spectrum;
static uint16_t s_density[MUSE_SPECTRUM_DENSITY_DB][MUSE_SPECTRUM_LEVELS];

static void hear(int n)
{
    static double due[3];   /* each network's share of the time, evenly */
    band_quiet();
    for (int i = 0; i < 3; i++) {
        due[i] += NETWORKS[s_air][i].busy / 100.0;
        if (due[i] < 1) continue;
        due[i]--;
        band_wifi(NETWORKS[s_air][i].channel, NETWORKS[s_air][i].db - 3 * band_chance(), 0, BAND_SAMPLES);
    }
    if (s_air == HOME && n % 3 == 0) band_tone(2406 + (int)(band_chance() * 72), 26, 160, 0, BAND_SAMPLES);   /* a Bluetooth speaker hops */
    if (s_air == OVEN && n % 3) band_oven(2455 + 4 * sin(n / 60.0), 9, 50);                       /* half of each cycle of the mains */
    muse_spectrum_snapshot_t heard;
    if (muse_spectrum_hear(&s_spectrum, band_heard(3), BAND_SAMPLES, &heard)) muse_spectrum_add(&s_spectrum, &heard);
}

/* Four seconds of each, over and over: the signals take long to make. */
static const muse_spectrum_sweep_t *next_sweep(void)
{
    enum { SWEEPS = 80 };
    static muse_spectrum_sweep_t made[AIRS][SWEEPS];
    static int count[AIRS];
    int n = count[s_air]++;
    if (n < SWEEPS) {
        hear(2 * n), hear(2 * n + 1);
        assert(muse_spectrum_take(&s_spectrum, &made[s_air][n]));
    }
    return &made[s_air][n % SWEEPS];
}

/* ---- The app's calls ---- */

int32_t dev_find(const char *name) { assert(!strcmp(name, "spectrum")); return 1; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    assert(dev == 1 && size >= 12);
    ((int32_t *)out)[1] = 1;
    ((float *)out)[2] = (float)s_state;
    return 1;
}
int32_t dev_call(int32_t dev, int32_t action, const void *params, int32_t len, const char *text)
{
    assert(dev == 1 && !action && !params && !len && !*text);
    assert(!s_saving);
    if (s_refuse) return GADGET_ERR_BUSY;
    s_starts++;
    return 0;
}
typedef struct { signed char rssi; unsigned char channel; char name[33]; } ssid_t;
static const ssid_t SSIDS[] = {
    { -47, 6, "Maple" }, { -58, 1, "Home" }, { -63, 6, "Studio" }, { -66, 4, "Printer" }, { -70, 1, "Cedar" }, { -74, 11, "Lakeview" }, { -80, 6, "" }, { -84, 9, "Attic" },
};
int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    assert(!offset);
    if (!strcmp(path, "/spectrum/density")) {
        assert(size == sizeof(muse_spectrum_density_t));
        s_density_into = buf;
        muse_apps_post(GADGET_EV_DONE, 10, size);
        return 10;
    }
    if (!strcmp(path, "/spectrum/ssids")) {
        assert(size == 24 * sizeof(ssid_t));
        s_ssids_into = buf;
        muse_apps_post(GADGET_EV_DONE, 11, sizeof SSIDS);
        return 11;
    }
    assert(!strcmp(path, "/spectrum/sweep") && size == sizeof(muse_spectrum_sweep_t) && size == 509);
    s_sweep_into = buf;
    muse_apps_post(GADGET_EV_DONE, 9, s_state == FAILED ? GADGET_ERR_ARG : s_deaf ? 0 : size);
    return 9;
}
int32_t state_local_save(const void *data, int32_t size) { assert(size == 4); memcpy(&s_seen, data, 4); s_saving = true; muse_apps_post(GADGET_EV_DONE, 7, size); return 7; }
int32_t state_local_load(void *buf, int32_t size)
{
    assert(size == 4);
    s_seen_into = buf;
    muse_apps_post(GADGET_EV_DONE, 8, s_seen ? size : GADGET_ERR_NOT_FOUND);
    return 8;
}
void sys_keep_awake(int32_t on) { s_kept_awake = on; }
int32_t ui_plot_bars(int32_t o, int32_t columns, const void *heights, int32_t len, const void *colors, int32_t colors_len)
{
    return gadget_ui_plot_bars(NULL, o, columns, heights, (uint32_t)len, colors, (uint32_t)colors_len);
}
int32_t ui_plot_levels(int32_t o, int32_t columns, const void *levels, int32_t len, const void *colors, int32_t colors_len)
{
    return gadget_ui_plot_levels(NULL, o, columns, levels, (uint32_t)len, colors, (uint32_t)colors_len);
}
static int32_t plot_runs(int32_t o, int32_t columns, const void *runs, int32_t len, const void *colors, int32_t colors_len)
{
    return gadget_ui_plot_runs(NULL, o, columns, runs, (uint32_t)len, colors, (uint32_t)colors_len);
}
int32_t cv_fill(int32_t c, int32_t color) { return gadget_cv_fill(NULL, c, color); }
int32_t cv_opa(int32_t c, int32_t opa) { return gadget_cv_opa(NULL, c, opa); }
int32_t cv_rect(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, int32_t color) { return gadget_cv_rect(NULL, c, x, y, w, h, r, color); }
int32_t cv_line(int32_t c, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t w, int32_t color) { return gadget_cv_line(NULL, c, x1, y1, x2, y2, w, color); }
int32_t cv_triangle(int32_t c, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3, int32_t color)
{
    return gadget_cv_triangle(NULL, c, x1, y1, x2, y2, x3, y3, color);
}

static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_DONE && a == 7) s_saving = false;
    if (type == GADGET_EV_DONE && a == 8 && b > 0) memcpy(s_seen_into, &s_seen, 4);
    if (type == GADGET_EV_DONE && a == 9 && b > 0) {
        memcpy(s_sweep_into, next_sweep(), sizeof(muse_spectrum_sweep_t));
        s_sweeps++;
    }
    if (type == GADGET_EV_DONE && a == 10) muse_spectrum_take_density(&s_spectrum, s_density_into);
    if (type == GADGET_EV_DONE && a == 11) memcpy(s_ssids_into, SSIDS, sizeof SSIDS);
    on_event(type, a, b);
}

/* The root's touches, as muse_app_view.c sends them. */
static void on_touch(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_event_code_t code = lv_event_get_code(e);
    muse_apps_post(code == LV_EVENT_PRESSED ? GADGET_EV_TOUCH_DOWN : code == LV_EVENT_PRESSING ? GADGET_EV_TOUCH_MOVE :
                   GADGET_EV_TOUCH_UP, p.x, p.y);
}

static void swipe_next(void) { press(400, 420, 100, 420); }

static void swipe_back(void) { press(100, 420, 400, 420); }
static void screen(int on) { muse_apps_post(GADGET_EV_SCREEN, on, 0); run(100); }

/* What the big label with this ending says. */
static int number_before(const char *ending)
{
    char text[32];
    for (int n = 0; n < 3000; n++) {
        snprintf(text, sizeof(text), "%d%s", n, ending);
        if (shows(text) && !(!strcmp(ending, " dB") && (n == 20 || n == 40))) return n;   /* not the scale's */
    }
    fprintf(stderr, "no number before %s\n", ending);
    abort();
}
static int number_after(const char *before, const char *ending)
{
    char text[48];
    for (int n = 0; n <= 100; n++) {
        snprintf(text, sizeof(text), "%s%d%s", before, n, ending);
        if (shows(text)) return n;
    }
    fprintf(stderr, "no number after %s\n", before);
    abort();
}
static void near_to(int value, int expected, int most)
{
    if (abs(value - expected) > most) fprintf(stderr, "%d isn't within %d of %d\n", value, most, expected);
    assert(abs(value - expected) <= most);
}

static void live(void)
{
    run(3000);
    assert(s_kept_awake && s_fps == 30);
    see("Wi-Fi channel 6");
    near_to(number_before(" MHz"), 2437, 1);
    near_to(number_before(" dB"), 36, 2);   /* 35 to 38 on the air */
    press(368, 340, 368, 340);   /* on channel 11, in the waterfall */
    see("2462 MHz");
    see("Wi-Fi channel 11");
    press(48, 200, 48, 200);     /* and on channel 1, in the trace */
    see("2412 MHz");
    press(56, 150, 200, 150);    /* a drag near it moves it, and isn't a swipe */
    see("Wi-Fi channel 6");
    near_to(number_before(" MHz"), 2436, 2);
    press(200, 150, 470, 150);
    press(0, 200, 0, 200);       /* the ends */
    see("2405 MHz");
    see("Wi-Fi channel 1");
    press(479, 200, 479, 200);
    see("2479 MHz");
    see("Wi-Fi channel 13");
    press(100, 40, 100, 40);     /* on the frequency */
    see("Wi-Fi channel 6");

    key(GADGET_BUTTON_PRIMARY);
    see("Paused");
    int sweeps = s_sweeps;
    run(2000);
    assert(!s_fps && s_sweeps == sweeps);
    press(368, 340, 368, 340);   /* the marker still reads the held picture */
    see("2462 MHz");
    see("Paused");
    screen(0), screen(1);        /* sleep doesn't end a pause */
    assert(!s_fps);
    key(GADGET_BUTTON_PRIMARY);
    assert(!shows("Paused") && s_fps == 30);
    screen(0);
    sweeps = s_sweeps;
    run(1000);
    assert(!s_fps && s_sweeps == sweeps);
    screen(1);
    run(200);
    assert(s_fps == 30 && s_sweeps > sweeps);
}

/* The canvas has this color in this area of the screen. */
static bool drawn(uint32_t color, int x1, int y1, int x2, int y2)
{
    uint16_t want = lv_color_to_u16(lv_color_hex(color));
    for (int y = y1; y <= y2; y++) for (int x = x1; x <= x2; x++) if (s_frame[y * SIZE + x] == want) return true;
    return false;
}

static void pages(void)
{
    enum { PRIMARY = 0xe9ddff, OVERLAP = 0xf2b8b5 };
    press(368, 340, 368, 340);
    press(376, 420, 76, 420);    /* a swipe that starts beside the marker */
    see("Often");
    run(500);
    assert(s_frame[SIZE * 383 + 230]);      /* the noise is there most of the time */
    assert(!s_frame[SIZE * 130 + 230]);     /* and nothing is 57 dB strong */
    swipe_next();
    run(9000);
    see("Use channel 11");
    see("Lakeview");
    assert(drawn(PRIMARY, 290, 200, 404, 320) && drawn(OVERLAP, 230, 270, 300, 328));   /* its shape, and channel 9's over it */
    press(213, 250, 213, 250);   /* channel 6 */
    see("Channel 6");
    see("Maple, Studio, Hidden");
    press(213, 250, 213, 250);   /* again: back to the best */
    see("Use channel 11");
    press(388, 44, 388, 44);     /* the switch: bars */
    run(600);
    near_to(number_after("Busy ", "% of the time"), 10, 5);
    assert(drawn(PRIMARY, 338, 300, 356, 328) && !drawn(OVERLAP, 0, 110, 479, 328));
    s_air = TIED;
    run(60000);
    see("Use channel 11");       /* channel 1 is as clear: the first stays */
    tap("Zigbee");
    see("Use channel 25");
    press(150, 250, 150, 250);
    see("Channel 15");
    press(388, 44, 388, 44);     /* there is no switch here */
    tap("Wi-Fi");
    see("Use channel 11");
    near_to(number_after("Busy ", "% of the time"), 30, 5);   /* still the bars */
    press(388, 44, 388, 44);
    see("Lakeview");
    s_air = HOME;
    key(GADGET_BUTTON_PRIMARY);
    see("Paused");
    assert(!s_fps);
    swipe_next();                /* there is no page after it */
    see("Use channel 11");
    swipe_back();
    see("Often");
    see("Paused");
    key(GADGET_BUTTON_PRIMARY);
    key(GADGET_BUTTON_SECONDARY);
    see("2462 MHz");
    assert(!s_exited);
    swipe_back();
    assert(s_exited);
}

/* Opened anew, as the charm does after each restart. */
static void reopen(int state)
{
    s_state = state;
    s_starts = 0;
    s_exited = false;
    on_start();
    run(300);
}

static void messages(void)
{
    static const struct { int state; const char *text; } WAITS[] = {
        { IN_CALL, "End your call first." }, { TIMER_RUNS, "Stop the timer or alarm on Home first." }, { MUSIC_PLAYS, "Stop the music first." },
        { NOTE_WAITS, "Connect your phone to send your voice note first." }, { UPDATING, "Wait for the update to finish." },
    };
    s_seen = 0;
    for (size_t i = 0; i < sizeof(WAITS) / sizeof(WAITS[0]); i++) {
        reopen(WAITS[i].state);
        see(WAITS[i].text);
        tap("Try Again");        /* still so */
        see(WAITS[i].text);
        assert(!s_starts && !s_seen);
    }
    assert(!s_fps && !s_kept_awake);
    s_state = OFF;
    key(GADGET_BUTTON_PRIMARY);  /* no longer, and the note hasn't been read yet */
    see("Go Offline\nto Listen?");
    assert(!s_starts);
    key(GADGET_BUTTON_PRIMARY);
    see("Opening Spectrum...");
    key(GADGET_BUTTON_PRIMARY);  /* nothing to press */
    assert(s_starts == 1 && s_seen);
    reopen(OFF);                 /* only once */
    see("Opening Spectrum...");
    assert(s_starts == 1);
    reopen(FAILED);
    see("The radio isn't responding.");
    tap("Try Again");
    see("Opening Spectrum...");
    assert(s_starts == 1);
    s_refuse = true;
    reopen(OFF);
    see("The radio isn't responding.");
    s_refuse = false;
    tap("Try Again");
    see("Opening Spectrum...");
    s_deaf = true;               /* nothing yet from the radio, then it stops for good */
    reopen(RUNNING);
    run(1000);
    see("10 s ago");
    s_deaf = false;
    run(1000);
    s_state = FAILED;
    run(300);
    see("The radio isn't responding.");
    tap("Try Again");
    see("Opening Spectrum...");
    assert(s_starts == 1);
}

static void minutes(int n) { s_now += (uint32_t)n * 60 * 1000 - 600; run(1200); }

/* Nobody is there: online again after 5 minutes, with the picture running, paused or never there. */
static void left_alone(void)
{
    reopen(RUNNING);
    minutes(4);
    press(200, 300, 200, 300);
    minutes(4);
    assert(!s_exited);
    key(GADGET_BUTTON_PRIMARY);
    minutes(5);
    assert(s_exited);
    reopen(FAILED);
    minutes(5);
    assert(s_exited);
    reopen(IN_CALL);             /* the charm is online: its own timeout does */
    minutes(5);
    assert(!s_exited);
    swipe_back();
    assert(s_exited);
}

static void scene(const char *name)
{
    static const struct { const char *name; int state, air; } STARTS[] = {
        { "spectrum-first", OFF, HOME }, { "spectrum-failed", FAILED, HOME }, { "spectrum-note", NOTE_WAITS, HOME },
        { "spectrum-oven", RUNNING, OVEN },
    };
    s_state = RUNNING;
    for (size_t i = 0; i < sizeof(STARTS) / sizeof(STARTS[0]); i++) {
        if (!strcmp(name, STARTS[i].name)) s_state = STARTS[i].state, s_air = STARTS[i].air;
    }
    on_start();
    const bool listening = !strcmp(name, "spectrum-listening"), usage = !strcmp(name, "spectrum-usage") || listening, picked = !strcmp(name, "spectrum-picked");
    const bool zigbee = !strcmp(name, "spectrum-zigbee"), density = !strcmp(name, "spectrum-density"), channels = usage || picked || zigbee || !strcmp(name, "spectrum-ssids");
    run(listening ? 1500 : 11000);
    if (!strcmp(name, "spectrum-marker")) press(368, 340, 368, 340);
    if (!strcmp(name, "spectrum-paused")) key(GADGET_BUTTON_PRIMARY);
    if (density || channels) swipe_next();
    if (channels) swipe_next();
    if (usage) press(388, 44, 388, 44);
    if (picked) press(213, 250, 213, 250);
    if (zigbee) tap("Zigbee");
    run(1100);
}

/* ---- The plots it draws with, a pixel at a time ---- */

static void plots(void)
{
    enum { W = 61, H = 47, X = 33, Y = 21 };
    static uint8_t levels[W * 60];
    static uint16_t colors[256], heights[7 * W];
    static const uint32_t LAYERS[8] = { 0x000000, 0xff0000, 0x00ff00, 0x0000ff, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff };
    static const uint16_t FILLS[8] = { 0, 0xf800, 0x07e0, 0x001f, 0xffff, 0xf800, 0x07e0, 0x001f };
    ui_clean(GADGET_UI_ROOT);
    int plot = ui_create(GADGET_W_PLOT, GADGET_UI_ROOT), over = ui_create(GADGET_W_OBJ, GADGET_UI_ROOT);
    ui_align(plot, GADGET_ALIGN_TOP_LEFT, X, Y);
    ui_align(over, GADGET_ALIGN_TOP_LEFT, X + 10, Y + 10);   /* what is over it, and drawn alone at times */
    ui_set(over, GADGET_P_WIDTH, 7), ui_set(over, GADGET_P_HEIGHT, 5), ui_set(over, GADGET_P_RADIUS, 0), ui_set(over, GADGET_P_BORDER_WIDTH, 0);
    srand(3);
    for (int i = 0; i < 256; i++) colors[i] = (uint16_t)rand();
    for (int n = 0; n < 300; n++) {
        int w = 20 + rand() % (W - 19), h = 20 + rand() % (H - 19), columns = 1 + rand() % w, rows = 1 + rand() % 60, count = 1 + rand() % 7;
        bool bars = n % 2;
        ui_set(plot, GADGET_P_WIDTH, w), ui_set(plot, GADGET_P_HEIGHT, h);
        for (int i = 0; i < columns * rows; i++) levels[i] = (uint8_t)rand();
        for (int i = 0; i < columns * count; i++) heights[i] = (uint16_t)(rand() % (h + 3));   /* a little too high, too */
        assert(!(bars ? ui_plot_bars(plot, columns, heights, columns * count * 2, LAYERS, (count + 1) * 4) :
                        ui_plot_levels(plot, columns, levels, columns * rows, colors, sizeof colors)));
        run(40);
        ui_set(over, GADGET_P_BG_COLOR, n % 3 ? 0xffffff : 0xff0000);
        run(40);
        uint16_t top = n % 3 ? 0xffff : 0xf800;
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            uint16_t want = colors[levels[j * rows / h * columns + i * columns / w]];
            if (bars) want = 0;
            for (int k = 0; bars && k < count; k++) if (heights[k * columns + i * columns / w] >= h - j) want = FILLS[k + 1];
            if (i >= 10 && i < 17 && j >= 10 && j < 15) want = top;
            assert(s_frame[(Y + j) * SIZE + X + i] == want);
        }
    }
    /* Bars of one layer redraw only what changed. */
    ui_set(over, GADGET_P_HIDDEN, 1);
    for (int n = 0; n < 200; n++) {
        static int w = W, h = H, columns = W;
        if (n % 10 == 0) w = 20 + rand() % (W - 19), h = 20 + rand() % (H - 19), columns = 1 + rand() % w;
        ui_set(plot, GADGET_P_WIDTH, w), ui_set(plot, GADGET_P_HEIGHT, h);
        for (int i = 0; i < columns; i++) if (rand() % 3) heights[i] = (uint16_t)(rand() % (h + 3));
        assert(!ui_plot_bars(plot, columns, heights, columns * 2, &LAYERS[n / 7 % 3], 8));
        run(40);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            assert(s_frame[(Y + j) * SIZE + X + i] == FILLS[n / 7 % 3 + (heights[i * columns / w] >= h - j)]);
        }
    }
    /* Ridges look the same drawn whole and in pieces, and the front one hides what is behind it. */
    ui_set(plot, GADGET_P_WIDTH, W), ui_set(plot, GADGET_P_HEIGHT, H);
    for (int n = 0; n < 100; n++) {
        static uint16_t whole[SIZE * SIZE];
        int16_t ridges[9][6];
        int points = 2 + rand() % 30, count = 1 + rand() % 9;
        for (int i = 0; i < points * count; i++) levels[i] = (uint8_t)rand();
        for (int i = 0; i < count; i++) {
            ridges[i][0] = (int16_t)(rand() % 400 - 200), ridges[i][1] = (int16_t)((H - i * 4) * 16 - rand() % 16), ridges[i][2] = (int16_t)(200 + rand() % 1200);
            ridges[i][3] = (int16_t)(rand() % 700), ridges[i][4] = (int16_t)(rand() % 50), ridges[i][5] = (int16_t)rand();
        }
        assert(!gadget_ui_plot_ridges(NULL, plot, points, levels, (uint32_t)(points * count), ridges, (uint32_t)count * 12));
        run(40);
        memcpy(whole, s_frame, sizeof whole);
        for (int k = 0; k < 4; k++) {
            const lv_area_t piece = { X + rand() % 30, Y + rand() % 20, X + 30 + rand() % 40, Y + 20 + rand() % 30 };
            lv_obj_invalidate_area(find(plot)->obj, &piece);
            run(40);
        }
        assert(!memcmp(whole, s_frame, sizeof whole));
    }
    static const uint8_t FLAT[4] = { 0, 0, 0, 0 };
    static const int16_t SAME[2][6] = { { 0, 20 * 16, W * 16, 0, 32, (int16_t)0xf800 }, { 0, 20 * 16, W * 16, 0, 32, 0x07e0 } };
    assert(!gadget_ui_plot_ridges(NULL, plot, 2, FLAT, 4, SAME, 24));
    run(40);
    assert(s_frame[(Y + 19) * SIZE + X + 30] == 0xf800 && s_frame[(Y + 20) * SIZE + X + 30] == 0xf800 && !s_frame[(Y + 17) * SIZE + X + 30]);
    assert(gadget_ui_plot_ridges(NULL, plot, 1, FLAT, 2, SAME, 24) == GADGET_ERR_ARG && gadget_ui_plot_ridges(NULL, plot, 2, FLAT, 3, SAME, 24) == GADGET_ERR_ARG);
    assert(gadget_ui_plot_ridges(NULL, plot, 2, FLAT, 4, SAME, 20) == GADGET_ERR_ARG && gadget_ui_plot_ridges(NULL, over, 2, FLAT, 4, SAME, 24) == GADGET_ERR_HANDLE);
    /* Pictures in runs, that repeat sideways, with a light in some and lines down others. */
    uint32_t shades[16];
    for (int i = 0; i < 16; i++) shades[i] = (uint32_t)rand() & 0xffffff;
    ui_set(over, GADGET_P_HIDDEN, 1);
    ui_set(plot, GADGET_P_LINE_COLOR, 0x00ff00), ui_set(plot, GADGET_P_LINE_OPA, 255);
    for (int n = 0; n < 200; n++) {
        static uint16_t runs[W * 60], halves[60];
        static uint8_t cells[W * 60];
        int w = 20 + rand() % (W - 19), h = 20 + rand() % 60, columns = 1 + rand() % W, rows = 1 + rand() % 60, count = 0;
        int light_x = rand() % (3 * columns) - columns, lines = n % 3 ? 0 : rand() % LV_MIN(5, columns);
        bool lit = n % 2;
        for (int j = 0; j < rows; j++) {
            for (int x = 0, run; x < columns; x += run) {
                int shade = rand() % 8;
                run = 1 + rand() % (columns - x);
                memset(&cells[j * columns + x], shade, (size_t)run);
                runs[count++] = (uint16_t)(shade << 12 | run);
            }
            halves[j] = (uint16_t)(rand() % 3 ? rand() % (columns * 8 + 40) : j % 2 ? 0 : 65535);
        }
        ui_set(plot, GADGET_P_WIDTH, w), ui_set(plot, GADGET_P_HEIGHT, h);
        assert(!plot_runs(plot, columns, runs, count * 2, shades, sizeof shades));
        ui_set(plot, GADGET_P_VER_DIV_LINES, lines);
        assert(ui_get(plot, GADGET_P_VER_DIV_LINES) == lines);
        assert(!lit || !gadget_ui_plot_light(NULL, plot, light_x, halves, (uint32_t)rows * 2, 0xffffff));
        run(40);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            uint32_t want = shades[0];
            if (j < rows) {
                double half = lit ? halves[j] / 16.0 : 0, away = fabs(fmod(i + 0.5 - light_x + 100.5 * columns, columns) - columns / 2.0);   /* from its middle */
                double above = lit && j ? fmin(halves[j - 1] / 16.0, columns / 2.0) : half, below = lit && j + 1 < rows ? fmin(halves[j + 1] / 16.0, columns / 2.0) : half;
                double slope = fmax(fabs(above - half), fabs(below - half)), reach = 1.5 * sqrt(1 + slope * slope) + 1;
                if (half > 0 && half < columns / 2.0 && (fabs(away - half) < reach || columns - away - half < reach)) continue;   /* its line */
                bool line = false;
                for (int k = 0; lines && k <= lines; k++) line |= i % columns == k * columns / (lines + 1);
                want = line ? 0x00ff00 : shades[cells[j * columns + i % columns] + (half >= columns / 2.0 || away < half ? 8 : 0)];
            }
            assert(s_frame[(Y + j) * SIZE + X + i] == lv_color_to_u16(lv_color_hex(want)));
        }
    }
    static const uint16_t BAD[] = { 3, 2 }, NOTHING[] = { 0, 4 }, SHADE[] = { 2 << 12 | 4 }, GOOD[] = { 4, 4 };
    assert(plot_runs(plot, 4, BAD, 4, shades, 8) == GADGET_ERR_ARG && plot_runs(plot, 4, NOTHING, 4, shades, 8) == GADGET_ERR_ARG);
    assert(plot_runs(plot, 4, SHADE, 2, shades, 8) == GADGET_ERR_ARG && plot_runs(plot, 5, GOOD, 4, shades, 8) == GADGET_ERR_ARG);
    assert(plot_runs(plot, 4, GOOD, 3, shades, 8) == GADGET_ERR_ARG && plot_runs(plot, 4, GOOD, 4, shades, 68) == GADGET_ERR_ARG);
    static uint16_t dot[4096];   /* what would take longest: a picture of one column, lines and lights all over it */
    for (int i = 0; i < 4096; i++) dot[i] = 1;
    assert(!plot_runs(plot, 1, dot, 60 * 2, shades, sizeof shades) && plot_runs(plot, 4096, dot, 4096 * 2, shades, 8) == GADGET_ERR_ARG);
    for (int i = 0; i < 60; i++) dot[i] = i % 2 ? 65535 : 1;
    assert(!gadget_ui_plot_light(NULL, plot, 0, dot, 60 * 2, 0));
    ui_set(plot, GADGET_P_VER_DIV_LINES, 100), ui_set(plot, GADGET_P_WIDTH, 30000000), ui_set(plot, GADGET_P_X, -21300000);
    run(40);
    ui_set(plot, GADGET_P_X, X);
    assert(!plot_runs(plot, 4, GOOD, 4, shades, 8) && gadget_ui_plot_light(NULL, plot, 0, BAD, 2, 0) == GADGET_ERR_ARG);
    ui_set(over, GADGET_P_HIDDEN, 0);
    /* Faded, and on a layer of its own: LVGL blends it, with a neighbor on a layer before it. */
    static const uint32_t WHITE[2] = { 0x000000, 0xffffff };
    static const uint16_t FULL[1] = { H };
    int before = ui_create(GADGET_W_OBJ, GADGET_UI_ROOT);
    ui_align(before, GADGET_ALIGN_TOP_LEFT, X, Y);
    ui_set(before, GADGET_P_WIDTH, W), ui_set(before, GADGET_P_HEIGHT, H);
    lv_obj_set_style_opa_layered(find(before)->obj, LV_OPA_50, 0);
    lv_obj_move_to_index(find(before)->obj, 0);
    ui_set(over, GADGET_P_HIDDEN, 1);
    ui_set(plot, GADGET_P_WIDTH, W), ui_set(plot, GADGET_P_HEIGHT, H);
    ui_set(GADGET_UI_ROOT, GADGET_P_BG_COLOR, 0x000000);
    ui_set(before, GADGET_P_BG_COLOR, 0x000000), ui_set(before, GADGET_P_BORDER_WIDTH, 0);
    for (int way = 0; way < 3; way++) {
        lv_obj_set_style_opa(find(plot)->obj, way == 1 ? LV_OPA_50 : LV_OPA_COVER, 0);
        lv_obj_set_style_opa_layered(find(plot)->obj, way == 2 ? LV_OPA_50 : LV_OPA_COVER, 0);
        assert(!ui_plot_bars(plot, 1, FULL, 2, WHITE, 8));
        run(40);
        for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
            int green = s_frame[(Y + j) * SIZE + X + i] >> 5 & 63;
            assert(way ? green > 24 && green < 40 : green == 63);
        }
    }
    assert(ui_plot_levels(plot, 0, levels, 4, colors, 512) == GADGET_ERR_ARG && ui_plot_levels(plot, 3, levels, 4, colors, 512) == GADGET_ERR_ARG);
    assert(ui_plot_levels(plot, 2, levels, 0, colors, 512) == GADGET_ERR_ARG && ui_plot_levels(plot, 2, levels, 4, colors, 510) == GADGET_ERR_ARG);
    assert(ui_plot_bars(plot, 2, heights, 4, LAYERS, 4) == GADGET_ERR_ARG && ui_plot_bars(plot, 2, heights, 4, LAYERS, 12) == GADGET_ERR_ARG);
    assert(ui_plot_bars(plot, 1, heights, 16, LAYERS, 36) == GADGET_ERR_ARG && ui_plot_bars(over, 2, heights, 4, LAYERS, 8) == GADGET_ERR_HANDLE);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    muse_spectrum_init(&s_spectrum, s_density);
    view_open();
    lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_root, on_touch, LV_EVENT_RELEASED, NULL);
    if (strcmp(argv[1], "flow")) {
        assert(argc == 3);
        scene(argv[1]);
        view_answer(argv[2]);
        return 0;
    }
    plots();
    reopen(RUNNING);
    live();
    pages();
    messages();
    left_alone();
    view_close();
    printf("ok\n");
    return 0;
}
