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

enum { LINES = 30, LINE_MS = 133 };                    /* four seconds */
enum { SKY = 40, TALL = 380 };                         /* px: over the picture nothing is ever drawn */

typedef struct {
    int16_t x, y, width, height, thick;                /* sixteenths of a pixel */
    uint16_t color;
} ridge_t;                                             /* ui_plot_ridges' */

static heard_t heard;
static uint8_t heights[LINES][BINS];                   /* the latest first */
static float means[LINES], live[BINS], swell[BINS], live_mean, mean;
static int last_row, read_op, state = -1, moves, plot, word;
static uint32_t line_ms, drawn_ms, moved_ms, well_ms;

/* ---- The picture ---- */

/* How strong a movement is, as a color: from deep violet over red and orange to white. RGB565, darker by light. */
static uint16_t tint(float strong, float light)
{
    static const float STOPS[][4] = {{0, 48, 28, 104}, {0.25f, 110, 40, 190}, {0.55f, 235, 70, 140}, {0.8f, 255, 165, 90}, {1, 255, 250, 225}};
    int s = 0;
    while (s < 3 && strong > STOPS[s + 1][0]) s++;
    float part = (strong - STOPS[s][0]) / (STOPS[s + 1][0] - STOPS[s][0]);
    int c[3];
    for (int i = 0; i < 3; i++) c[i] = (int)((STOPS[s][i + 1] + (STOPS[s + 1][i + 1] - STOPS[s][i + 1]) * part) * light);
    return (uint16_t)(c[0] >> 3 << 11 | c[1] >> 2 << 5 | c[2] >> 3);
}

/* The front line follows what is heard, softened over time and over neighbors: only the picture is, not what is detected. */
static void follow(uint32_t ms)
{
    static const float WEIGHTS[] = {0.06f, 0.24f, 0.4f, 0.24f, 0.06f};
    float part = ms / (ms + 90.0f);
    live_mean += (mean - live_mean) * part;
    for (int i = 0; i < BINS; i++) {
        float level = 0;
        for (int k = -2; k <= 2; k++) if (i + k >= 0 && i + k < BINS) level += WEIGHTS[k + 2] * heard.levels[i + k];
        level = state == RUNS ? fmaxf(level / 127, 0) : 0;
        live[i] += (level - live[i]) * part;
        heights[0][i] = (uint8_t)(255 * fminf(live[i] * (0.2f + 0.9f * live[i]), 1) * swell[i]);
    }
    means[0] = live_mean;
}

static void draw(uint32_t now)
{
    static ridge_t lines[LINES];
    follow(now - drawn_ms < 100 ? now - drawn_ms : 100);
    drawn_ms = now;
    if (now - line_ms >= LINE_MS) {                    /* the front line stays as it is and moves away; a new one begins */
        line_ms = now - line_ms < 2 * LINE_MS ? line_ms + LINE_MS : now;
        __builtin_memmove(heights[1], heights[0], sizeof heights - sizeof heights[0]);
        __builtin_memmove(&means[1], &means[0], sizeof means - sizeof means[0]);
    }
    float late = (now - line_ms) / (float)LINE_MS;
    for (int i = 0; i < LINES; i++) {
        float away = (i + late) / LINES, near = 1 / (1 + 2.4f * away), half = 250 * near + 30;
        float light = (1 - 0.75f * away) * fminf(i + late * 2, 1) * fminf((LINES - i - late) / 3, 1);   /* none comes or goes at once */
        lines[i] = (ridge_t){
            (int16_t)((240 - half) * 16), (int16_t)((96 - SKY + 314 * (near - 0.294f) / 0.706f) * 16), (int16_t)(half * 32),
            (int16_t)(170 * near * 16), (int16_t)((1 + 2 * near) * 16), tint(0.2f + 0.8f * fmaxf(0, fminf(means[i] / FULL, 1)), light)};
    }
    ui_plot_ridges(plot, BINS, heights, sizeof heights, lines, sizeof lines);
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
            ui_set(plot, P_WIDTH, charm_px(240));
            ui_set(plot, P_HEIGHT, TALL);
            ui_align(plot, ALIGN_TOP_MID, 0, SKY);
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
    if (heard.state != state && (heard.state != TOO_FEW || now - well_ms > 3000)) show(heard.state);
    if (heard.state != RUNS || heard.row == last_row) return;
    last_row = heard.row;
    int sum = 0;
    for (int i = 0; i < BINS; i++) sum += heard.levels[i];
    mean = sum / (127.0f * BINS);
    if (mean > (moves ? RESTS : MOVES)) moved_ms = now;
    int moving = now - moved_ms < REST_MS;
    if (moving != moves) show_word(moving);
}

/* ---- The app ---- */

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    for (int i = 0; i < BINS; i++) swell[i] = sinf(3.14159265f * i / (BINS - 1));   /* the lines lie flat at their ends */
    moved_ms = (uint32_t)sys_millis() - REST_MS;
    show(STARTS);
    sys_frame_rate(60);
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (!read_op) read_op = file_read("/sensing/levels", 0, &heard, sizeof heard);
    if (read_op < 0) read_op = 0;
    if (state == RUNS || state == STARTS) draw((uint32_t)now_ms);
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
