/* What moves nearby, by the Wi-Fi it disturbs: a landscape of the last seconds, one line for each moment and one point on it for each
 * of the Wi-Fi's frequencies. One antenna knows that something moves, not where, so nothing here looks like a place. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

#include <math.h>

GADGET_MANIFEST("{\"api\":\"1.18\",\"name\":\"movement\",\"title\":\"Movement\",\"icon\":\"pulse\",\"color\":\"purple\","
                "\"description\":\"See someone move, by the Wi-Fi around you.\",\"requires\":[\"sensing\"]}");

/* The sensing device's states, and its file. */
enum { STARTS, RUNS, NO_WIFI, TOO_FEW };
enum { BINS = 52 };
typedef struct {
    int32_t state, row;
    int8_t levels[BINS];                               /* about 0 still, to 127 */
} heard_t;

/* Of the mean level: over the first it is movement, and it lasts until it stayed under the other. To be tuned in real rooms. */
#define MOVES 0.10f
#define RESTS 0.06f
#define REST_MS 1500
#define FULL 0.6f             /* of the mean level: the brightest color */

enum { ROWS = 30, ROW_MS = 133 };
enum { WIDE = 240, HIGH = 200 };                       /* the picture, a dp a pixel */
enum { TINTS = 8, SHADES = 31 };

static heard_t heard;
static struct {
    int8_t levels[BINS];
    float mean;
} rows[ROWS];                                          /* a ring; first: the latest */
static int first, count, drawn, last_row, read_op, state = -1, moves, plot, word;
static uint32_t row_ms, moved_ms, well_ms;
static float swell[BINS];                              /* the lines lie flat at their ends */
static uint16_t colors[256];                           /* RGB565: black, then each tint's shades */
static uint8_t picture[HIGH * WIDE];

/* ---- The picture ---- */

static void prepare(void)
{
    static const struct {
        float at, red, green, blue;
    } STOPS[] = {{0, 48, 28, 104}, {0.25f, 110, 40, 190}, {0.55f, 235, 70, 140}, {0.8f, 255, 165, 90}, {1, 255, 250, 225}};
    for (int t = 0; t < TINTS; t++) {
        float at = t / (TINTS - 1.0f);
        int s = 0;
        while (at > STOPS[s + 1].at) s++;
        float part = (at - STOPS[s].at) / (STOPS[s + 1].at - STOPS[s].at);
        for (int i = 1; i <= SHADES; i++) {
            float light = i / (float)SHADES;
            int red = (int)((STOPS[s].red + (STOPS[s + 1].red - STOPS[s].red) * part) * light);
            int green = (int)((STOPS[s].green + (STOPS[s + 1].green - STOPS[s].green) * part) * light);
            int blue = (int)((STOPS[s].blue + (STOPS[s + 1].blue - STOPS[s].blue) * part) * light);
            colors[t * SHADES + i] = (uint16_t)(red >> 3 << 11 | green >> 2 << 5 | blue >> 3);
        }
    }
    for (int i = 0; i < BINS; i++) swell[i] = sinf(3.14159265f * i / (BINS - 1)) / 127;
}

/* From the front to the back: each line hides what is behind it. */
static void draw(uint32_t now)
{
    static uint8_t top[WIDE];                          /* the highest pixel drawn so far */
    float late = fminf((now - row_ms) / (float)ROW_MS, 1);
    if (drawn && late == 1) return;                    /* it stands still until the next line */
    drawn = late == 1;
    for (int i = 0; i < WIDE; i++) top[i] = HIGH;
    for (int i = 0; i < HIGH * WIDE; i++) picture[i] = 0;
    for (int j = 0; j < count; j++) {
        int at = (first + j) % ROWS;
        float away = (j + late) / ROWS, near = 1 / (1 + 2.4f * away);
        float base = 40 + 157 * (near - 0.294f) / 0.706f, half = 15 + 103 * near, tall = 85 * near;
        float active = fmaxf(0, fminf(rows[at].mean / FULL, 1)), light = SHADES * (1 - 0.75f * away), thick = 0.6f + near * 0.8f;
        int tint = (int)(active * (TINTS - 1) + 0.5f) * SHADES;
        int from = (int)(WIDE / 2 - half), to = (int)(WIDE / 2 + half);
        float per = (BINS - 1) / (2 * half), y = base;
        for (int x = from; x < to; x++) {
            float bin = (x + 1 - WIDE / 2 + half) * per;
            int b = bin < 0 ? 0 : bin >= BINS - 1 ? BINS - 2 : (int)bin;
            float left = fmaxf(rows[at].levels[b], 0) * swell[b], right = fmaxf(rows[at].levels[b + 1], 0) * swell[b + 1];
            float next = base - tall * (left + (right - left) * (bin - b));
            float low = fmaxf(fminf(y, next), 0), high = fmaxf(y, next) + thick;
            for (int p = (int)low; p < high && p < top[x]; p++) {
                float cover = fminf(p + 1, high) - fmaxf(p, low);
                int shade = (int)(cover * light);
                if (shade > 0) picture[p * WIDE + x] = (uint8_t)(tint + shade);
            }
            if (low < top[x]) top[x] = (uint8_t)low;
            y = next;
        }
    }
    ui_plot_levels(plot, WIDE, picture, sizeof picture, colors, sizeof colors);
}

/* ---- What it says ---- */

static void say(const char *text, int color)
{
    ui_set_text(word, P_TEXT, text);
    ui_set(word, P_TEXT_COLOR, color);
}

static void show_word(int moving)
{
    moves = moving;
    say(moves ? "Movement" : "Still", moves ? MUSE_CHARM_ON_BACKGROUND : MUSE_CHARM_ON_SURFACE_VARIANT);
}

static void show(int next)
{
    int landscape = state == STARTS || state == RUNS, was = state;
    state = next;
    if (state == NO_WIFI) {
        charm_message("Connect to Wi-Fi first. Movement shows in how your router's signal arrives.", 0);
    } else if (state == TOO_FEW) {
        charm_message("Your router answers too rarely. Go closer to it.", 0);
    } else {
        if (!landscape) {
            ui_clean(UI_ROOT);
            plot = ui_create(W_PLOT, UI_ROOT);
            ui_set(plot, P_WIDTH, charm_px(WIDE));
            ui_set(plot, P_HEIGHT, charm_px(HIGH));
            ui_align(plot, ALIGN_CENTER, 0, charm_px(-20));
            word = charm_label(UI_ROOT, FONT_HEADLINE, 98);
        }
        if (state == STARTS) say("Listening", MUSE_CHARM_ON_SURFACE_VARIANT);
        else if (was != RUNS) show_word(0);
    }
}

static void take(void)
{
    uint32_t now = (uint32_t)sys_millis();
    if (heard.state != TOO_FEW) well_ms = now;
    if (heard.state != state && (heard.state != TOO_FEW || now - well_ms > 3000)) {
        if (heard.state != RUNS) count = 0;
        show(heard.state);
    }
    if (heard.state != RUNS || heard.row == last_row) return;
    last_row = heard.row;
    row_ms = now;
    drawn = 0;
    first = (first + ROWS - 1) % ROWS;
    if (count < ROWS) count++;
    int sum = 0;
    for (int i = 0; i < BINS; i++) sum += rows[first].levels[i] = heard.levels[i];
    float mean = rows[first].mean = sum / (127.0f * BINS);
    if (mean > (moves ? RESTS : MOVES)) moved_ms = now;
    int moving = count > 1 && now - moved_ms < REST_MS;
    if (moving != moves) show_word(moving);
}

/* ---- The app ---- */

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    prepare();
    moved_ms = (uint32_t)sys_millis() - REST_MS;
    show(STARTS);
    sys_frame_rate(15);
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (!read_op) read_op = file_read("/sensing/levels", 0, &heard, sizeof heard);
    if (read_op < 0) read_op = 0;
    if (state == RUNS) draw((uint32_t)now_ms);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (charm_back(type, a, charm_button_up(type, a, b))) {
        sys_exit();
    } else if (type == EV_DONE && a == read_op) {
        read_op = 0;
        if (b == sizeof heard) take();
    }
}
