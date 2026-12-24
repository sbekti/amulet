/* The time in other cities, now or up to 12 hours from now. The charm knows the zones and their daylight saving. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.13\",\"name\":\"worldclock\",\"title\":\"World Clock\",\"icon\":\"globe\",\"color\":\"blue\","
                "\"description\":\"The time in other cities, now or at another hour.\"}");

enum { WAITING, EMPTY, CITIES, CITY, REGIONS, ADD };   /* the screens */
enum { TICK = 1, MAX_CITIES = 8, MAX_ROWS = 40, NAME = 40, HERE = -1 };
enum { DAY = 24 * 60, QUARTER = 15, NOW = 12 * 60 / QUARTER, STEPS = 2 * NOW };   /* the bar's middle is now */

typedef struct {
    int32_t version, count;
    uint32_t cities[MAX_CITIES];   /* a hash of each zone's name: its number may be another one after an update */
} state_t;

static state_t state = {.version = 1}, saved;
static int screen, load_op, asleep, count, zone, step, seeking;
static int zones[MAX_CITIES];
static char region[NAME];
static charm_row_style_t row_style;

/* What the screen has to tap: rows with a zone each, or a region's first. */
static int rows, row_button[MAX_ROWS], row_zone[MAX_ROWS], add;
static struct {
    int zone, button, detail, time;
} shown[MAX_CITIES + 1];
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

/* ---- Text ---- */

/* "23:41", or "11:41" with AM or PM after the sign; without one, neither. */
static char *add_clock(char *s, int at, char sign)
{
    int h = at % DAY / 60, h24 = sys_info(INFO_CLOCK_24H) == 1;
    s = h24 ? charm_two_digits(s, h) : charm_add_number(s, (h + 11) % 12 + 1);
    *s++ = ':';
    s = charm_two_digits(s, at % 60);
    *s = 0;
    if (h24 || !sign) return s;
    *s++ = sign;
    return charm_add_text(s, h < 12 ? "AM" : "PM");
}

static char *add_weekday(char *s, int at)
{
    static const char *const DAYS[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"};   /* 1970 began on a Thursday */
    return charm_add_text(s, DAYS[at / DAY % 7]);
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

/* ---- The list ---- */

static void show_times(void)
{
    char text[32], *end;
    int at = minute(), from = local(at, HERE);
    for (int i = 0; i <= count; i++) {
        int there = local(at, shown[i].zone), apart = there - from, h = there % DAY / 60;
        add_clock(text, there, '\n');
        ui_set_text(shown[i].time, P_TEXT, text);
        if (i) {
            end = charm_add_text(text, !apart ? "Same time" : apart < 0 ? "-" : "+");
            if (apart) end = charm_add_text(add_hours(end, apart < 0 ? -apart : apart), " h");
            if (there / DAY != from / DAY) add_weekday(charm_add_text(end, ", "), there);
        } else {
            add_date(text, there);
        }
        ui_set_text(shown[i].detail, P_TEXT, text);
        ui_set(shown[i].button, P_BG_COLOR, h >= 6 && h < 18 ? MUSE_CHARM_SURFACE_HIGH : MUSE_CHARM_SURFACE);   /* day is lighter */
    }
}

static void add_shown(int list, int of, const char *name)
{
    charm_action_t row = charm_row(list, row_style, name);
    ui_set(row.label, P_WIDTH, charm_px(108));
    ui_align(row.label, ALIGN_LEFT_MID, charm_px(14), charm_px(-9));
    int detail = charm_label(row.button, FONT_BODY, 0), time = charm_label(row.button, FONT_BODY, 0);
    ui_align(detail, ALIGN_LEFT_MID, charm_px(14), charm_px(9));
    ui_set(detail, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE_VARIANT);
    ui_align(time, ALIGN_RIGHT_MID, charm_px(-14), 0);
    ui_set(time, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    ui_set(time, P_TEXT_ALIGN, TEXT_ALIGN_RIGHT);
    shown[rows].zone = of;
    shown[rows].detail = detail;
    shown[rows].time = time;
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

static void show_cities(void)
{
    char name[NAME];
    rows = 0;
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
    add_shown(list, HERE, "Here");
    for (int i = 0; i < count; i++) add_shown(list, zones[i], city_of(zones[i], name));
    add = 0;
    if (count < MAX_CITIES) {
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
    int at = minute();
    if (step != NOW) at = (at / QUARTER + (step < NOW && at % QUARTER) + step - NOW) * QUARTER;   /* on the quarters */
    int there = local(at, zone), from = local(at, HERE), apart = there - from, h = there % DAY / 60;
    add_clock(text, there, 0);
    ui_set_text(face.time, P_TEXT, text);
    ui_set_text(half, P_TEXT, sys_info(INFO_CLOCK_24H) == 1 ? "" : h < 12 ? "AM" : "PM");
    ui_set_text(sky, P_TEXT, h >= 6 && h < 18 ? MUSE_CHARM_ICON_WB_SUNNY : MUSE_CHARM_ICON_BEDTIME);
    add_date(text, there);
    ui_set_text(date, P_TEXT, text);
    if (apart) {
        end = charm_add_text(add_hours(text, apart < 0 ? -apart : apart), " h ");
        charm_add_text(end, apart < 0 ? "behind" : "ahead");
    } else {
        charm_add_text(text, "Same time as here");
    }
    ui_set_text(difference, P_TEXT, text);
    charm_add_text(add_clock(text, from, ' '), " here");
    ui_set_text(here, P_TEXT, text);
    charm_enable(now, step != NOW);
}

static void show_city(int of)
{
    char name[NAME];
    screen = CITY;
    zone = of;
    step = NOW;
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
    bar = charm_seek_bar(41, 180, STEPS);
    charm_seek_show(bar, NOW);
    remove_city = charm_icon_action(-52, 82, 48, 0);
    ui_set_text(remove_city.label, P_TEXT, MUSE_CHARM_ICON_DELETE);
    now = charm_action(28, 82, 100, 0);
    ui_set_text(now.label, P_TEXT, "Now");
    show_city_time();
}

static void drag(int event)
{
    seeking = event != UI_RELEASED;
    step = ui_get(bar.bar, P_VALUE);
    charm_seek_show(bar, step);
    show_city_time();
}

static void back_to_now(void)
{
    step = NOW;
    charm_seek_show(bar, step);
    show_city_time();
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

static void open_region(int first)
{
    char name[NAME];
    sys_zone(first, name, NAME);
    set_region(name);
    if (in_region("Etc/", region)) {
        if (!listed(first)) zones[count++] = first;
        show_cities();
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
    show_cities();
}

/* ---- The app ---- */

static void tick(void)
{
    if (screen == CITIES) show_times();
    else if (screen == CITY) show_city_time();
    else if (screen == WAITING && !load_op) show_cities();
    sys_timer(TICK, minute() ? 60000 - (int)(sys_time() % 60000) : 1000, 0);
}

static void tapped(int button)
{
    if (button == add) show_regions();
    else if (screen == CITY && button == remove_city.button) remove_shown();
    else if (screen == CITY && button == now.button) back_to_now();
    for (int i = 0; i < rows; i++) {
        if (button != row_button[i]) continue;
        if (screen == REGIONS) {
            open_region(row_zone[i]);
        } else if (screen == ADD) {
            zones[count++] = row_zone[i];
            show_cities();
        } else if (row_zone[i] != HERE) {
            show_city(row_zone[i]);
        }
        return;
    }
}

static void back(void)
{
    if (screen == CITY || screen == REGIONS) show_cities();
    else if (screen == ADD) show_regions();
    else sys_exit();
}

static void save(void)
{
    if (load_op) return;   /* nothing known to save */
    state.count = count;
    for (int i = 0; i < MAX_CITIES; i++) state.cities[i] = i < count ? hash_of(zones[i]) : 0;
    int same = state.count == saved.count;
    for (int i = 0; i < count; i++) same &= state.cities[i] == saved.cities[i];
    if (!same && state_local_save(&state, sizeof state) >= 0) saved = state;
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
        saved = (state_t){0};
    }
    show_cities();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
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
    int up = charm_button_up(type, a, b), touched = charm_tap(type, a, b);
    if (up == BUTTON_PRIMARY) {
        if (screen == CITY) back_to_now();
        else if (add) show_regions();
    } else if (type == EV_UI && screen == CITY && a == bar.bar) {
        drag(b);
    } else if (!seeking && charm_back(type, a, up)) {
        back();
    } else if (type == EV_DONE && a == load_op) {
        restore(b);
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
