/* A level: lying flat, two discs that meet, and on an edge, a horizon that the screen fills up to. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

#include <math.h>

GADGET_MANIFEST("{\"api\":\"1.18\",\"name\":\"level\",\"title\":\"Level\",\"icon\":\"target\",\"color\":\"mint\","
                "\"description\":\"See if something is level, flat or on edge.\",\"requires\":[\"tilt\"]}");

#define DEGREES 57.29578f
#define TO_EDGE 50            /* degrees from flat; back at 40, so it doesn't flicker between the two */
#define TO_FLAT 40
#define FACE_DOWN 130
#define LEVEL 0.5f            /* degrees: green under this, until over the other */
#define NOT_LEVEL 0.8f
#define MOVED 0.03f           /* g */
#define LIT_MS (2 * 60000)    /* without a movement */
#define HINT_MS 4000
#define NO_READING_MS 6000     /* the charm tries again after 5 s */
#define DISC 96               /* dp */
#define APART 36              /* dp from the middle, at 10 degrees or more */
enum { COLUMNS = 480 };
#define GREEN 0x0b5a2b        /* deep, for a screen of it: less light, and white text on it is easy to read */
#define GREEN_FRONT 0x37a35f

typedef struct {
    float x, y;               /* degrees: flat, to the right and up; on edge, x is the horizon's turn */
} angle_t;

static int tilt, plot, marks, discs[2], number, hint, touch;
static int on_edge, green, shown = -1, lit, failed;
static uint32_t moved_ms, read_ms;
static float now[3], rest[3];
static angle_t zero;

/* Steady numbers while it lies still, and at once with the hand that moves it. ms: since the last frame. */
static int read_tilt(float ms)
{
    gadget_reading_t r;
    if (dev_read(tilt, &r, sizeof r) < 3) return 0;
    float far = 0;
    for (int i = 0; i < 3; i++) far = fmaxf(far, fabsf(r.v[i] - now[i]));
    float slow = 250 - 220 * fminf(far / 0.05f, 1), part = ms / (ms + slow);
    int first = !now[0] && !now[1] && !now[2];
    for (int i = 0; i < 3; i++) now[i] += (r.v[i] - now[i]) * (first ? 1 : part);
    return 1;
}

static angle_t measure(float from_flat, float plane)
{
    if (!on_edge) {
        float per = plane > 0 ? from_flat / plane : 0;
        return (angle_t){now[0] * per, now[1] * per};
    }
    return (angle_t){atan2f(now[0], now[1]) * DEGREES, 0};
}

static void show_hint(const char *text)
{
    ui_set_text(hint, P_TEXT, text);
}

static void set_zero(angle_t a)
{
    zero = a;
    show_hint(a.x || a.y ? "Zero is set here" : "");
}

static void show_number(float degrees)
{
    int tenths = (int)(degrees * 10 + 0.5f);
    char text[12];
    if (tenths == shown) return;
    shown = tenths;
    char *p = charm_add_number(text, tenths / 10);
    *p++ = '.';
    charm_add_text(charm_add_number(p, tenths % 10), "°");
    ui_set_text(number, P_TEXT, text);
}

static void draw_edge(float turn)
{
    static int drawn = 1 << 30;
    static uint16_t heights[COLUMNS];
    int half = charm_px(120), slope = (int)(tanf(turn / DEGREES) * 1024), key = slope * 2 + green;
    if (key == drawn) return;
    drawn = key;
    for (int i = 0; i < COLUMNS; i++) {
        int height = half - (2 * i + 1 - COLUMNS) * half / COLUMNS * slope / 1024;
        heights[i] = (uint16_t)(height < 0 ? 0 : height > 2 * half ? 2 * half : height);
    }
    int32_t colors[] = {green ? GREEN : MUSE_CHARM_BACKGROUND, green ? GREEN_FRONT : MUSE_CHARM_SURFACE_HIGH};
    ui_plot_bars(plot, COLUMNS, heights, sizeof heights, colors, sizeof colors);
}

static void draw_flat(angle_t a, float degrees)
{
    static int drawn[2] = {1 << 30};
    float far = degrees > 10 ? charm_px(APART) / degrees : charm_px(APART) / 10.0f;
    int x = (int)roundf(a.x * far), y = (int)roundf(-a.y * far);
    if (x == drawn[0] && y == drawn[1]) return;
    drawn[0] = x;
    drawn[1] = y;
    ui_align(discs[0], ALIGN_CENTER, -x, charm_px(-20) - y);
    ui_align(discs[1], ALIGN_CENTER, x, charm_px(-20) + y);
}

static void colors(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, green ? GREEN : MUSE_CHARM_BACKGROUND);
    ui_set(discs[0], P_BG_COLOR, green ? GREEN_FRONT : MUSE_CHARM_SURFACE_HIGH);
    ui_set(discs[1], P_BG_COLOR, green ? GREEN_FRONT : MUSE_CHARM_ON_SURFACE_VARIANT);
}

static void view(int edge)
{
    on_edge = edge;
    ui_set(plot, P_HIDDEN, !edge);
    ui_set(marks, P_HIDDEN, !edge);
    ui_set(discs[0], P_HIDDEN, edge);
    ui_set(discs[1], P_HIDDEN, edge);
    ui_align(number, ALIGN_CENTER, charm_px(5), edge ? 0 : charm_px(84));   /* the sign beside it doesn't count for the middle */
}

static void build(void)
{
    ui_clean(UI_ROOT);
    plot = ui_create(W_PLOT, UI_ROOT);
    ui_set(plot, P_WIDTH, charm_px(240));
    ui_set(plot, P_HEIGHT, charm_px(240));
    ui_align(plot, ALIGN_CENTER, 0, 0);
    marks = charm_box(0, 240, 4);
    for (int side = -1; side <= 1; side += 2) ui_align(charm_shape(marks, 24, 3, 0, MUSE_CHARM_ON_BACKGROUND), ALIGN_CENTER, side * charm_px(98), 0);
    for (int i = 0; i < 2; i++) {
        discs[i] = charm_shape(UI_ROOT, DISC, DISC, 0, 0);
        ui_set(discs[i], P_RADIUS, RADIUS_CIRCLE);
    }
    ui_set(discs[1], P_BG_OPA, 200);   /* the one behind shows through where they meet */
    number = charm_label(UI_ROOT, FONT_DISPLAY, 0);
    ui_set(number, P_TEXT_COLOR, MUSE_CHARM_ON_BACKGROUND);
    hint = charm_label(UI_ROOT, FONT_BODY, -98);
    ui_set(hint, P_TEXT_COLOR, MUSE_CHARM_ON_BACKGROUND);
    show_hint("Tap to set zero");
    touch = charm_box(0, 240, 240);
    ui_on(touch, CHARM_TAP);
    view(0);
    colors();
}

static void awake(void)
{
    lit = 1;
    moved_ms = (uint32_t)sys_millis();
    for (int i = 0; i < 3; i++) rest[i] = now[i];
    sys_keep_awake(2);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    tilt = dev_find("tilt");
    read_ms = (uint32_t)sys_millis();
    build();
    awake();
    sys_timer(1, HINT_MS, 0);
    sys_frame_rate(60);
}

GADGET_EXPORT(on_frame) void on_frame(int32_t ms)
{
    static uint32_t last_ms;
    uint32_t now_ms = (uint32_t)ms, passed = now_ms - last_ms;
    last_ms = now_ms;
    if (!read_tilt(passed < 100 ? passed : 100)) {
        if (!failed && now_ms - read_ms > NO_READING_MS) {
            failed = 1;
            charm_message("No reading from the motion sensor. Restart the charm.", 0);
            sys_keep_awake(0);
            sys_frame_rate(0);
        }
        return;
    }
    read_ms = now_ms;
    if (fabsf(now[0] - rest[0]) + fabsf(now[1] - rest[1]) + fabsf(now[2] - rest[2]) > MOVED) awake();
    else if (lit && now_ms - moved_ms > LIT_MS) {
        lit = 0;
        sys_keep_awake(0);
    }

    float plane = sqrtf(now[0] * now[0] + now[1] * now[1]), from_flat = atan2f(plane, now[2]) * DEGREES;
    if (from_flat > FACE_DOWN) return;   /* nobody sees it, and it has no way up */
    int edge = from_flat > (on_edge ? TO_FLAT : TO_EDGE);
    if (edge != on_edge) {
        view(edge);
        set_zero((angle_t){0, 0});
    }
    angle_t a = measure(from_flat, plane);
    a.x -= zero.x;
    a.y -= zero.y;
    if (on_edge) a.x -= 90 * roundf(a.x / 90);   /* any edge may be the lower one */
    float degrees = sqrtf(a.x * a.x + a.y * a.y);
    int level = degrees < (green ? NOT_LEVEL : LEVEL);
    if (level != green) {
        green = level;
        colors();
    }
    show_number(degrees);
    if (on_edge) draw_edge(a.x);
    else draw_flat(a, degrees);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int up = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    if (charm_back(type, a, up)) {
        sys_exit();
    } else if (failed) {
        return;
    } else if ((up == BUTTON_PRIMARY || tapped == touch) && shown >= 0) {
        float plane = sqrtf(now[0] * now[0] + now[1] * now[1]);
        set_zero(zero.x || zero.y ? (angle_t){0, 0} : measure(atan2f(plane, now[2]) * DEGREES, plane));
        awake();
    } else if (type == EV_TIMER) {
        if (!zero.x && !zero.y) show_hint("");
    } else if (type == EV_SCREEN && a == 1) {
        read_ms = (uint32_t)sys_millis();
        awake();
    }
}
