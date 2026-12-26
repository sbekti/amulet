/* The time in other cities, now or up to 12 hours from now, on a map with its day and night. The charm knows the zones
 * and their daylight saving. */
#ifdef __wasm__   /* small before fast: what has to be fast, the firmware draws */
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#endif
#include <math.h>

#include "../../esp32/components/muse_apps/sdk/charm.h"
#include "map.h"

GADGET_MANIFEST("{\"api\":\"1.15\",\"name\":\"worldclock\",\"title\":\"World Clock\",\"icon\":\"globe\",\"color\":\"blue\","
                "\"description\":\"The time in other cities, now or at another hour.\"}");

enum { WAITING, EMPTY, MAP, CITIES, CITY, REGIONS, ADD };   /* the screens */
enum { TICK = 1, MOVING, MAX_CITIES = 8, MAX_ROWS = 40, NAME = 40, HERE = -1, STARS = 8, TURNS = 3 };
enum { DAY = 24 * 60, QUARTER = 15, NOW = 12 * 60 / QUARTER, STEPS = 2 * NOW };   /* the bar's middle is now */

typedef struct {
    int32_t version, count;
    uint32_t cities[MAX_CITIES];   /* a hash of each zone's name: its number may be another one after an update */
} state_t;

static state_t state = {.version = 1}, saved;
static int screen, load_op, save_op, asleep, count, zone, step, seeking, city_from, add_from;
static int zones[MAX_CITIES];
static char region[NAME];
static charm_row_style_t row_style;

/* What the screen has to tap: rows with a zone each, or a region's first. */
static int rows, row_button[MAX_ROWS], row_zone[MAX_ROWS], add;
static struct {
    int zone, button, detail, time, half, stars;
} shown[MAX_CITIES + 1];

/* The map goes around: it is there TURNS times, one after the other. While it moves it is taken back, unseen, by whole
 * turns to the one in the middle, so it has no end. */
static struct {
    int zone, pin, spot, time;   /* spot: what a finger hits around the dot */
} pins[TURNS * (MAX_CITIES + 1)];
static int view, land, passed, caption, pinned, view_x;   /* view_x: how far it was moved */
static charm_action_t list_button, add_button;   /* Add is Now while the time is another */
static int date, sky, half, difference, here;
static charm_clock_t face;
static charm_seek_t bar;
static charm_action_t remove_city, now;

/* ---- Zones and times, in minutes since 1970 ---- */

/* 0 until the charm knows the time and its own zone. */
static int minute(void)
{
    int at = (int)(sys_time() / 60000);
    return sys_zone_offset(HERE, at) % 15 ? 0 : at;   /* an offset is a multiple of 15, an error isn't */
}

static int local(int at, int in)
{
    return at + sys_zone_offset(in, at);
}

/* The minute that the bar is at: now, or a quarter of an hour. */
static int chosen(void)
{
    int at = minute();
    return step == NOW ? at : (at / QUARTER + (step < NOW && at % QUARTER) + step - NOW) * QUARTER;
}

/* Its city, as people write it: "Asia/Ho_Chi_Minh" is Ho Chi Minh. */
static const char *city_of(int of, char *name)
{
    if (sys_zone(of, name, NAME) < 0) *name = 0;
    const char *city = name;
    for (char *c = name; *c; c++) {
        if (*c == '/') city = c + 1;
        if (*c == '_') *c = ' ';
    }
    return city;
}

static uint32_t hash_of(int of)
{
    char name[NAME];
    uint32_t hash = 2166136261u;   /* FNV-1a */
    if (sys_zone(of, name, NAME) < 0) return 0;
    for (const char *c = name; *c; c++) hash = (hash ^ (uint8_t)*c) * 16777619u;
    return hash;
}

/* The city is on the list. */
static int listed(int of)
{
    for (int i = 0; i < count; i++) {
        if (zones[i] == of) return 1;
    }
    return 0;
}

/* Where its city is in PLACES, or -1: UTC has none, nor has the charm's own zone when only the phone knows it. */
static int place_of(int of)
{
    uint32_t hash = hash_of(of);
    for (int i = 0; hash && i < (int)(sizeof PLACES / sizeof *PLACES); i++) {
        if (PLACES[i].hash == hash) return i;
    }
    return -1;
}

/* ---- The sun ---- */

#define TURN 6.2831853f
#define DEGREE (TURN / 360)

typedef struct {
    float sine, cosine;   /* of the latitude where it is overhead */
    int x;                /* there on the map */
} sun_t;

static float angle(double degrees)
{
    return (float)(degrees - 360 * (int)(degrees / 360)) * DEGREE;
}

/* To about 0.01 degrees (the Astronomical Almanac's short formula). */
static sun_t sun_at(int at)
{
    double days = at / 1440.0 - 10957.5;   /* since noon on January 1, 2000 */
    float anomaly = angle(357.528 + .9856003 * days), tilt = 23.439f * DEGREE;
    float along = angle(280.46 + .9856474 * days) + (1.915f * sinf(anomaly) + .02f * sinf(2 * anomaly)) * DEGREE;
    float east = atan2f(cosf(tilt) * sinf(along), cosf(along)) - angle(280.46062 + 360.98564737 * days);
    float sine = sinf(tilt) * sinf(along);
    return (sun_t){sine, sqrtf(1 - sine * sine), (int)((east / TURN + 2.5f) * MAP_WIDTH) % MAP_WIDTH};
}

/* How high it is over a place, in degrees. */
static int sun_height(sun_t sun, int place)
{
    float latitude = PLACES[place].latitude / 10.0f * DEGREE, hour = (PLACES[place].x - sun.x) * (TURN / MAP_WIDTH);
    return 90 - (int)(acosf(sinf(latitude) * sun.sine + cosf(latitude) * sun.cosine * cosf(hour)) / DEGREE);
}

/* The same over a zone's city, or by its clock where it has no place. */
static int sun_over(sun_t sun, int of, int there)
{
    int place = place_of(of), h = there % DAY / 60;
    return place >= 0 ? sun_height(sun, place) : h >= 6 && h < 18 ? 45 : -45;
}

/* ---- Text ---- */

/* "23:41", or "11:41" with AM or PM after the sign; without one, neither. */
static char *add_clock(char *s, int at, char sign)
{
    s = charm_time_of_day(s, at % DAY);
    *s = 0;
    if (sys_info(INFO_CLOCK_24H) == 1 || !sign) return s;
    *s++ = sign;
    return charm_add_text(s, at % DAY < DAY / 2 ? "AM" : "PM");
}

static char *add_weekday(char *s, int at)
{
    static const char *const DAYS[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"};   /* 1970 began on a Thursday */
    return charm_add_text(s, DAYS[at / DAY % 7]);
}

/* "11:41 PM", and its weekday if that isn't `day`'s: "11:41 PM Fri" */
static char *add_moment(char *s, int at, int day)
{
    s = add_clock(s, at, ' ');
    return at / DAY == day / DAY ? s : add_weekday(charm_add_text(s, " "), at);
}

/* "Fri, Dec 25" */
static void add_date(char *s, int at)
{
    static const char *const MONTHS[] = {"Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec", "Jan", "Feb"};
    /* Days since March 1, 2000: a leap day is then a year's last. Until 2100. */
    int days = (at / DAY - 11017) % 1461, day = days - days / 365 * 365;
    if (days == 1460) day = 365;
    int month = (5 * day + 2) / 153;
    s = charm_add_text(add_weekday(s, at), ", ");
    s = charm_add_text(charm_add_text(s, MONTHS[month]), " ");
    charm_add_number(s, day - (153 * month + 2) / 5 + 1);
}

/* "5:30", "14" */
static char *add_hours(char *s, int minutes)
{
    s = charm_add_number(s, minutes / 60);
    if (minutes % 60) {
        *s++ = ':';
        s = charm_two_digits(s, minutes % 60);
        *s = 0;
    }
    return s;
}

/* ---- The bar ---- */

/* From 12 hours ago to 12 hours on. Now is in its middle, and a little wider than the other steps: easy to come back to. */
enum { WIDER = 2, MIDDLE = NOW + WIDER };

static void add_bar(int y, int width)
{
    bar = charm_seek_bar(y, width, 2 * MIDDLE);
    ui_set(bar.dot, P_BG_COLOR, MUSE_CHARM_PRIMARY);
    ui_style(bar.bar, PART_INDICATOR, P_BG_OPA, 0);   /* filled from now on, not from its start */
    passed = charm_shape(UI_ROOT, 0, 6, 3, MUSE_CHARM_PRIMARY);
    ui_align(passed, ALIGN_CENTER, 0, charm_px(y));
    ui_set(bar.bar, P_INDEX, -1);   /* its dot over that */
}

static void show_bar(void)
{
    int from_middle = step > NOW ? step - NOW + WIDER : step < NOW ? step - NOW - WIDER : 0;
    int away = charm_px(bar.width) * from_middle / bar.max;
    charm_seek_show(bar, MIDDLE + from_middle);
    ui_set(passed, P_WIDTH, away < 0 ? -away : away);
    ui_set(passed, P_X, away / 2);
}

/* ---- The map ---- */

/* The firmware draws the map from its runs, and the day as each row's light. How wide that is changes only with the date:
 * through the hours, the same widths move sideways. */
static void draw_day(int at)
{
    static uint16_t halves[MAP_HEIGHT];
    static int day;
    sun_t sun = sun_at(at);
    if (day != at / DAY) {
        float slope = sun.sine / sun.cosine;
        day = at / DAY;
        for (int y = 0; y < MAP_HEIGHT; y++) {
            float c = -slope * SLOPES[y] / 4096;
            halves[y] = c >= 1 ? 0 : c <= -1 ? MAP_WIDTH * 8 : (uint16_t)(acosf(c) * (MAP_WIDTH * 16 / TURN));
        }
    }
    ui_plot_light(land, sun.x, halves, sizeof halves, 0xd9d9de);
}

static void show_map_times(void)
{
    char text[32];
    int at = chosen(), from = local(at, HERE), away = step != NOW;
    draw_day(at);
    for (int i = 0; i < pinned; i++) {
        add_moment(text, local(at, pins[i].zone), from);
        ui_set_text(pins[i].time, P_TEXT, text);
    }
    if (away) add_moment(charm_add_text(text, "Here at "), from, local(minute(), HERE));
    else charm_add_text(text, "Now");
    ui_set_text(caption, P_TEXT, text);
    ui_set(add_button.label, P_TEXT_FONT, away ? FONT_SMALL : FONT_ICON);
    ui_set_text(add_button.label, P_TEXT, away ? "Now" : MUSE_CHARM_ICON_ADD);
    ui_set(add_button.button, P_HIDDEN, !away && count == MAX_CITIES);
    show_bar();
}

enum { PIN_LINE = 25 };   /* pixels: a line's height */

typedef struct {
    int x, y, x2, y2;
} box_t;

/* Also around the map's sides. */
static int overlap(box_t a, box_t b)
{
    int apart = (b.x - a.x + MAP_WIDTH) % MAP_WIDTH;   /* from a's left on to b's */
    return (apart < a.x2 - a.x || MAP_WIDTH - apart < b.x2 - b.x) && a.y < b.y2 && b.y < a.y2;
}

enum { SPOT = 24 };

/* A city's dot, and its name and time in `box`. */
static void add_pin(int of, int x, int y, box_t box)
{
    char name[NAME];
    int pin = ui_create(W_OBJ, view), left = box.x > x;
    ui_set(pin, P_X, box.x);
    ui_set(pin, P_Y, box.y);
    ui_set(pin, P_WIDTH, box.x2 - box.x);
    ui_set(pin, P_HEIGHT, box.y2 - box.y);
    ui_set(pin, P_BG_OPA, 0);
    ui_set(pin, P_PAD_ALL, 0);
    ui_set(pin, P_SCROLLABLE, 0);
    ui_on(pin, CHARM_TAP | UI_RELEASED);
    for (int i = 0; i < 2; i++) {
        int l = ui_create(W_LABEL, pin);
        ui_set(l, P_TEXT_FONT, FONT_SMALL);
        ui_set(l, P_TEXT_COLOR, i ? MUSE_CHARM_ON_SURFACE : 0xffffff);
        ui_align(l, left ? ALIGN_TOP_LEFT : ALIGN_TOP_RIGHT, 0, i * PIN_LINE);
        if (i) pins[pinned].time = l;
        else ui_set_text(l, P_TEXT, city_of(of, name));
    }
    int spot = charm_shape(view, SPOT, SPOT, 0, 0), dot = charm_shape(spot, 11, 11, 6, of == HERE ? 0xffffff : 0xf29d2e);
    ui_set(spot, P_BG_OPA, 0);
    ui_set(spot, P_CLICKABLE, 1);
    ui_on(spot, CHARM_TAP | UI_RELEASED);
    ui_set(spot, P_X, x - charm_px(SPOT) / 2);
    ui_set(spot, P_Y, y - charm_px(SPOT) / 2);
    ui_align(dot, ALIGN_CENTER, 0, 0);
    ui_set(dot, P_BORDER_COLOR, 0);
    ui_set(dot, P_BORDER_WIDTH, 3);
    pins[pinned].zone = of;
    pins[pinned].spot = spot;
    pins[pinned++].pin = pin;
}

/* The cities on the map, each with its name on a side where it covers no other city, if there is one. */
static void add_pins(void)
{
    static const int8_t SIDES[][2] = {{1, 0}, {-1, 0}, {1, -26}, {1, 26}, {-1, 26}, {-1, -26}};
    enum { DOT = 11, GAP = 16, SIDE_COUNT = sizeof SIDES / sizeof *SIDES };
    int zone_of[MAX_CITIES + 1], place[MAX_CITIES + 1], home = place_of(HERE), n = 0;
    box_t dots[MAX_CITIES + 1], names[MAX_CITIES + 1];
    if (home >= 0) zone_of[n] = HERE, place[n++] = home;
    for (int i = 0; i < count; i++) {
        int at = place_of(zones[i]);
        if (at >= 0 && at != home) zone_of[n] = zones[i], place[n++] = at;
    }
    for (int i = 0; i < n; i++) {
        int x = PLACES[place[i]].x, y = PLACES[place[i]].y;
        dots[i] = (box_t){x - DOT, y - DOT, x + DOT, y + DOT};
    }
    pinned = 0;
    int longest = ui_text_width(FONT_SMALL, sys_info(INFO_CLOCK_24H) == 1 ? "00:00 Wed" : "10:00 AM Wed") + 4;
    for (int i = 0; i < n; i++) {
        char name[NAME];
        int x = PLACES[place[i]].x, y = PLACES[place[i]].y, width = ui_text_width(FONT_SMALL, city_of(zone_of[i], name)) + 4;
        if (width < longest) width = longest;
        for (int side = 0, free = 0; side < SIDE_COUNT && !free; side++) {
            box_t at = {SIDES[side][0] > 0 ? x + GAP : x - GAP - width, y + SIDES[side][1] - PIN_LINE, 0, 0};
            at.x2 = at.x + width;
            at.y2 = at.y + 2 * PIN_LINE;
            free = at.y >= 0 && at.y2 <= MAP_HEIGHT;
            for (int j = 0; free && j < n; j++) free = (j == i || !overlap(at, dots[j])) && (j >= i || !overlap(at, names[j]));
            if (!side || free) names[i] = at;
        }
        for (int turn = 0; turn < TURNS; turn++) {
            box_t at = names[i];
            at.x += turn * MAP_WIDTH;
            at.x2 += turn * MAP_WIDTH;
            add_pin(zone_of[i], x + turn * MAP_WIDTH, y, at);
        }
    }
}

/* To the same place in the middle of the turns, with room on both sides. */
static void center_map(void)
{
    enum { ROOM = (TURNS * MAP_WIDTH - 480 - MAP_WIDTH) / 2 };
    view_x = ROOM + ((view_x - ROOM) % MAP_WIDTH + MAP_WIDTH) % MAP_WIDTH;
    if (view_x != ui_get(view, P_SCROLL_X)) ui_scroll_to(view, view_x, 0, 0);   /* else it would stop a little on its way */
}

/* While it moves: from a finger's touch, or its leaving, until the map has been still for a while. */
static void follow_map(int touched)
{
    static int still;
    int was = view_x;
    view_x = ui_get(view, P_SCROLL_X);
    still = touched || view_x != was ? 0 : still + 1;
    center_map();
    if (still < 10) sys_timer(MOVING, 100, 0);
}

/* Where the map opens: the place a little left of the middle, for the name beside it. */
static void look_at(int place)
{
    view_x = place < 0 ? 0 : PLACES[place].x - charm_px(73);
}

/* A round button over the map, at a corner of it. */
static charm_action_t map_button(int x, const char *icon)
{
    charm_action_t a = charm_icon_action(x, -90, 48, 0);
    ui_set_text(a.label, P_TEXT, icon);
    return a;
}

static void show_map(void)
{
    /* Sea to land by night, and from 8 on by day. Grays that the panel's 16 bits have without a tint. */
    static const int32_t COLORS[] = {0x080808, 0x101010, 0x212021, 0x292829, 0, 0, 0, 0, 0x181818, 0x393839, 0x5a595a, 0x7b797b};
    screen = MAP;
    rows = add = seeking = 0;
    ui_clean(UI_ROOT);
    view = ui_create(W_OBJ, UI_ROOT);
    ui_set(view, P_WIDTH, charm_px(240));
    ui_set(view, P_HEIGHT, MAP_HEIGHT);
    ui_set(view, P_RADIUS, 0);
    ui_set(view, P_PAD_ALL, 0);
    ui_set(view, P_SCROLL_DIR, DIR_HOR);
    ui_set(view, P_SCROLLBAR_MODE, SCROLLBAR_OFF);
    ui_on(view, UI_PRESSED | UI_RELEASED);
    land = ui_create(W_PLOT, view);
    ui_set(land, P_WIDTH, TURNS * MAP_WIDTH);
    ui_set(land, P_HEIGHT, MAP_HEIGHT);
    ui_plot_runs(land, MAP_WIDTH, LAND, sizeof LAND, COLORS, sizeof COLORS);
    ui_set(land, P_VER_DIV_LINES, 23);   /* an hour apart */
    ui_set(land, P_LINE_COLOR, 0xffffff);
    ui_set(land, P_LINE_OPA, 28);

    add_pins();
    int edge = charm_shape(UI_ROOT, 30, 196, 0, 0);   /* a swipe from here goes back, as Wear's do where a map moves */
    ui_set(edge, P_BG_OPA, 0);
    ui_set(edge, P_CLICKABLE, 1);
    list_button = map_button(-92, MUSE_CHARM_ICON_FORMAT_LIST_BULLETED);
    add_button = map_button(92, MUSE_CHARM_ICON_ADD);
    add_bar(90, 200);
    caption = charm_label(UI_ROOT, FONT_SMALL, 109);
    ui_set(caption, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    show_map_times();
    center_map();
}

/* ---- The list ---- */

/* A row's sky, from its top to its foot, by how high the sun is. Text on it has a contrast of 4.5:1 or more. */
static const struct {
    int8_t height;
    uint8_t top[3], foot[3];
} SKIES[] = {
    {-90, {10, 14, 38}, {20, 26, 60}},   {-18, {10, 14, 38}, {20, 26, 60}},    {-8, {24, 28, 74}, {74, 58, 110}},
    {-1, {52, 58, 116}, {170, 82, 60}},  {5, {70, 96, 152}, {150, 96, 60}},   {15, {44, 96, 164}, {60, 110, 162}},
    {60, {30, 92, 176}, {50, 110, 176}}, {90, {30, 92, 176}, {50, 110, 176}},
};

static int blend(const uint8_t *a, const uint8_t *b, int part, int whole)
{
    int color = 0;
    for (int i = 0; i < 3; i++) color = color << 8 | (a[i] + (b[i] - a[i]) * part / whole);
    return color;
}

static void show_sky(int row, int height)
{
    int i = 0;
    while (height > SKIES[i + 1].height) i++;
    int part = height - SKIES[i].height, whole = SKIES[i + 1].height - SKIES[i].height;
    ui_set(shown[row].button, P_BG_COLOR, blend(SKIES[i].top, SKIES[i + 1].top, part, whole));
    ui_set(shown[row].button, P_BG_GRAD_COLOR, blend(SKIES[i].foot, SKIES[i + 1].foot, part, whole));
    ui_set(shown[row].stars, P_HIDDEN, height > -10);
}

static void show_times(void)
{
    char text[32], *end;
    int at = minute(), from = local(at, HERE), h24 = sys_info(INFO_CLOCK_24H) == 1;
    sun_t sun = sun_at(at);
    for (int i = 0; i <= count; i++) {
        int there = local(at, shown[i].zone), apart = there - from, h = there % DAY / 60;
        add_clock(text, there, 0);
        ui_set_text(shown[i].time, P_TEXT, text);
        ui_set_text(shown[i].half, P_TEXT, h24 ? "" : h < 12 ? "AM" : "PM");
        if (i) {
            end = charm_add_text(text, !apart ? "Same time" : apart < 0 ? "-" : "+");
            if (apart) end = charm_add_text(add_hours(end, apart < 0 ? -apart : apart), " h");
            if (there / DAY != from / DAY) add_weekday(charm_add_text(end, ", "), there);
        } else {
            add_date(charm_add_text(text, "Here, "), there);
        }
        ui_set_text(shown[i].detail, P_TEXT, text);
        show_sky(i, sun_over(sun, shown[i].zone, there));
    }
}

static void add_shown(int list, int of, const char *name)
{
    int h24 = sys_info(INFO_CLOCK_24H) == 1;
    charm_action_t row = charm_row(list, row_style, name);
    ui_set(row.button, P_BG_GRAD_DIR, GRAD_VER);
    int stars = shown[rows].stars = ui_create(W_OBJ, row.button);
    ui_set(stars, P_WIDTH, charm_px(90));
    ui_set(stars, P_HEIGHT, charm_px(44));
    ui_set(stars, P_BG_OPA, 0);
    ui_set(stars, P_PAD_ALL, 0);
    ui_set(stars, P_CLICKABLE, 0);
    ui_set(stars, P_SCROLLABLE, 0);
    ui_align(stars, ALIGN_CENTER, charm_px(22), 0);
    ui_set(stars, P_INDEX, 0);   /* behind the text */
    for (int i = 0; i < STARS; i++) {
        int star = charm_shape(stars, 1, 1, 0, 0xc0c0c8);
        ui_set(star, P_X, charm_px((i * 48 + rows * 26) % 88));
        ui_set(star, P_Y, charm_px((i * 20 + rows * 14) % 43));
    }
    ui_set(row.label, P_WIDTH, charm_px(136));
    ui_set(row.label, P_TEXT_COLOR, 0xffffff);
    ui_align(row.label, ALIGN_LEFT_MID, charm_px(14), charm_px(-8));
    int detail = shown[rows].detail = charm_label(row.button, FONT_SMALL, 0);
    ui_align(detail, ALIGN_LEFT_MID, charm_px(14), charm_px(10));
    int time = shown[rows].time = charm_label(row.button, FONT_HEADLINE, 0);
    ui_align(time, ALIGN_RIGHT_MID, charm_px(-14), h24 ? 0 : charm_px(-8));
    ui_set(time, P_TEXT_COLOR, 0xffffff);
    int half_day = shown[rows].half = charm_label(row.button, FONT_SMALL, 0);
    ui_align(half_day, ALIGN_RIGHT_MID, charm_px(-14), charm_px(10));
    ui_set(detail, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set(half_day, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    shown[rows].zone = of;
    shown[rows].button = row_button[rows] = row.button;
    row_zone[rows++] = of;
}

/* West to east, as their times are. */
static void sort_cities(void)
{
    int at = minute();
    for (int i = 1; i < count; i++) {
        for (int j = i; j && local(at, zones[j]) < local(at, zones[j - 1]); j--) {
            int other = zones[j];
            zones[j] = zones[j - 1];
            zones[j - 1] = other;
        }
    }
}

/* The list; or, with nothing to list, what there is to say. */
static void show_cities(void)
{
    char name[NAME];
    rows = seeking = 0;
    step = NOW;
    if (!minute()) {
        screen = WAITING;
        charm_message("The time isn't set yet. See Settings, Date & Time.", 0);
        return;
    }
    if (!count) {
        screen = EMPTY;
        add = charm_message("See the time in other cities.", "Add City").button;
        return;
    }
    screen = CITIES;
    sort_cities();
    ui_clean(UI_ROOT);
    int list = charm_list("World Clock");
    const char *own = city_of(HERE, name);
    add_shown(list, HERE, *own ? own : "Here");
    for (int i = 0; i < count; i++) add_shown(list, zones[i], city_of(zones[i], name));
    add = 0;
    if (count < MAX_CITIES) {
        charm_group(list);
        charm_action_t row = charm_row(list, row_style, "Add City");
        charm_row_icon(row, MUSE_CHARM_ICON_ADD);
        add = row.button;
    }
    show_times();
}

/* ---- A city ---- */

static void show_city_time(void)
{
    char text[40], *end;
    int at = chosen();
    int there = local(at, zone), from = local(at, HERE), apart = there - from, h = there % DAY / 60;
    add_clock(text, there, 0);
    ui_set_text(face.time, P_TEXT, text);
    ui_set_text(half, P_TEXT, sys_info(INFO_CLOCK_24H) == 1 ? "" : h < 12 ? "AM" : "PM");
    ui_set_text(sky, P_TEXT, sun_over(sun_at(at), zone, there) >= 0 ? MUSE_CHARM_ICON_WB_SUNNY : MUSE_CHARM_ICON_BEDTIME);
    add_date(text, there);
    ui_set_text(date, P_TEXT, text);
    if (apart) {
        end = charm_add_text(add_hours(text, apart < 0 ? -apart : apart), " h ");
        charm_add_text(end, apart < 0 ? "behind" : "ahead");
    } else {
        charm_add_text(text, "Same time as here");
    }
    ui_set_text(difference, P_TEXT, text);
    charm_add_text(add_moment(text, from, local(minute(), HERE)), " here");
    ui_set_text(here, P_TEXT, text);
    charm_enable(now, step != NOW);
    show_bar();
}

static void show_city(int of)
{
    char name[NAME];
    city_from = screen;
    screen = CITY;
    zone = of;
    seeking = rows = add = 0;
    ui_clean(UI_ROOT);
    ui_set_text(charm_label(UI_ROOT, FONT_BODY, -92), P_TEXT, city_of(of, name));
    date = charm_label(UI_ROOT, FONT_BODY, -73);
    ui_set(date, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    face = charm_clock(-40);
    sky = charm_label(UI_ROOT, FONT_ICON, 0);
    ui_align(sky, ALIGN_CENTER, charm_px(-68), charm_px(-40));
    ui_set(sky, P_TEXT_COLOR, MUSE_CHARM_PRIMARY);
    half = charm_label(UI_ROOT, FONT_BODY, 0);
    ui_align(half, ALIGN_CENTER, charm_px(68), charm_px(-40));
    difference = charm_label(UI_ROOT, FONT_BODY, -7);
    ui_set(difference, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    here = charm_label(UI_ROOT, FONT_BODY, 12);
    add_bar(41, 180);
    remove_city = charm_icon_action(-52, 82, 48, 0);
    ui_set_text(remove_city.label, P_TEXT, MUSE_CHARM_ICON_DELETE);
    now = charm_action(28, 82, 100, 0);
    ui_set_text(now.label, P_TEXT, "Now");
    show_city_time();
}

static void go_to(int to)
{
    if (to == step) return;
    step = to;
    if (screen == MAP) show_map_times();
    else show_city_time();
}

static void drag(int event)
{
    seeking = event != UI_RELEASED;
    int from_middle = ui_get(bar.bar, P_VALUE) - MIDDLE;
    go_to(from_middle > WIDER ? NOW + from_middle - WIDER : from_middle < -WIDER ? NOW + from_middle + WIDER : NOW);
}

/* ---- Adding and removing ---- */

/* The part before the first '/' of a zone's name. */
static int in_region(const char *name, const char *of)
{
    while (*of && *name == *of) name++, of++;
    return !*of && *name == '/';
}

static void add_row(int list, int of, const char *text)
{
    if (rows == MAX_ROWS) return;
    row_button[rows] = charm_row(list, row_style, text).button;
    row_zone[rows++] = of;
}

static void set_region(const char *name)
{
    int n = 0;
    for (; name[n] && name[n] != '/'; n++) region[n] = name[n];
    region[n] = 0;
}

static void show_regions(void)
{
    char name[NAME];
    if (screen != ADD) add_from = screen;
    screen = REGIONS;
    rows = add = 0;
    *region = 0;
    ui_clean(UI_ROOT);
    int list = charm_list("Add City");
    for (int i = 0; sys_zone(i, name, NAME) >= 0; i++) {   /* in order, so a region's cities are together */
        if (*region && in_region(name, region)) continue;
        set_region(name);
        add_row(list, i, in_region("Etc/", region) ? "UTC" : region);
    }
}

static void save(void)
{
    if (load_op) return;   /* nothing known to save */
    state.count = count;
    for (int i = 0; i < MAX_CITIES; i++) state.cities[i] = i < count ? hash_of(zones[i]) : 0;
    charm_save(&save_op, &saved, &state, sizeof state);
}

/* Back to where Add City was: the map shows where the city is. */
static void add_city(int of)
{
    int place = place_of(of);
    zones[count++] = of;
    save();
    if (add_from == CITIES || place < 0) {
        show_cities();
    } else {
        look_at(place);
        show_map();
    }
}

static void open_region(int first)
{
    char name[NAME];
    sys_zone(first, name, NAME);
    set_region(name);
    if (in_region("Etc/", region)) {
        if (listed(first)) show_cities();
        else add_city(first);
        return;
    }
    screen = ADD;
    rows = 0;
    ui_clean(UI_ROOT);
    int list = charm_list(region);
    for (int i = first; sys_zone(i, name, NAME) >= 0 && in_region(name, region); i++) {
        if (!listed(i)) add_row(list, i, city_of(i, name));
    }
}

static void remove_shown(void)
{
    int kept = 0;
    for (int i = 0; i < count; i++) {
        if (zones[i] != zone) zones[kept++] = zones[i];
    }
    count = kept;
    save();
    if (count && city_from == MAP) show_map();
    else show_cities();
}

/* ---- The app ---- */

/* The map, once there is something to put on it. */
static void open_first(void)
{
    if (minute() && count) {
        sort_cities();   /* as the list does, so that nothing is left to save */
        look_at(place_of(HERE));
        show_map();
    } else {
        show_cities();
    }
}

static void tick(void)
{
    if (screen == CITIES) show_times();
    else if (screen == MAP) show_map_times();
    else if (screen == CITY) show_city_time();
    else if (screen == WAITING && !load_op) open_first();
    sys_timer(TICK, minute() ? 60000 - (int)(sys_time() % 60000) : 1000, 0);
}

static void tapped(int button)
{
    if (screen == MAP) {
        for (int i = 0; i < pinned; i++) {
            if ((button == pins[i].pin || button == pins[i].spot) && pins[i].zone != HERE) {
                show_city(pins[i].zone);
                return;
            }
        }
        if (button == list_button.button) show_cities();
        else if (button == add_button.button && step != NOW) go_to(NOW);
        else if (button == add_button.button && count < MAX_CITIES) show_regions();
        return;
    }
    if (button == add) show_regions();
    else if (screen == CITY && button == remove_city.button) remove_shown();
    else if (screen == CITY && button == now.button) go_to(NOW);
    for (int i = 0; i < rows; i++) {
        if (button != row_button[i]) continue;
        if (screen == REGIONS) {
            open_region(row_zone[i]);
        } else if (screen == ADD) {
            add_city(row_zone[i]);
        } else if (row_zone[i] != HERE) {
            show_city(row_zone[i]);
        }
        return;
    }
}

static void back(void)
{
    if (screen == CITIES || (screen == CITY && city_from == MAP) || (screen == REGIONS && add_from == MAP)) show_map();
    else if (screen == CITY || screen == REGIONS) show_cities();
    else if (screen == ADD) show_regions();
    else sys_exit();
}

static void restore(int size)
{
    load_op = 0;
    if (size == sizeof saved && saved.version == 1 && saved.count >= 0 && saved.count <= MAX_CITIES) {
        char name[NAME];
        for (int i = 0; sys_zone(i, name, NAME) >= 0; i++) {
            uint32_t hash = hash_of(i);
            for (int j = 0; j < saved.count; j++) {
                if (saved.cities[j] == hash && !listed(i)) zones[count++] = i;
            }
        }
    } else {
        saved = state;
    }
    open_first();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
    step = NOW;
    row_style = charm_row_style();
    load_op = state_local_load(&saved, sizeof saved);
    if (load_op < 0) restore(0);
    tick();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    charm_saved(&save_op, type, a, b);
    int up = charm_button_up(type, a, b), touched = charm_tap(type, a, b);
    if (screen == MAP && type == EV_UI && (b == UI_PRESSED || b == UI_RELEASED)) follow_map(1);
    if (up == BUTTON_PRIMARY) {
        if (screen == CITY || (screen == MAP && step != NOW)) go_to(NOW);
        else if (screen == MAP) show_cities();
        else if (add) show_regions();
    } else if (screen == MAP && !seeking && type == EV_GESTURE && a == GESTURE_UP) {
        show_cities();   /* as its button does */
    } else if (type == EV_UI && (screen == CITY || screen == MAP) && a == bar.bar) {
        drag(b);
    } else if (!seeking && charm_back(type, a, up)) {
        back();
    } else if (type == EV_DONE && a == load_op) {
        restore(b);
    } else if (type == EV_TIMER && a == MOVING) {
        if (screen == MAP) follow_map(0);
    } else if (type == EV_TIMER && a == TICK) {
        if (!asleep) tick();
    } else if (type == EV_SCREEN) {
        asleep = !a;
        if (asleep) save();
        else tick();
    } else if (touched) {
        tapped(touched);
    }
}

#ifdef __wasm__
#pragma clang attribute pop
#endif
