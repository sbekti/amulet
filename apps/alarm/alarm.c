/* Alarms at times of day. The charm keeps and rings them (sys_alarms); this shows and changes them. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.16\",\"name\":\"alarm\",\"title\":\"Alarm\",\"icon\":\"bell\",\"color\":\"orange\","
                "\"description\":\"Wake up on the days you choose.\"}");

enum { WAITING, FAILED, LIST, ALARM, TIME, REPEAT };
enum { TICK = 1, MAX = 8, NEW = -1, EVERY_DAY = 127, WEEKDAYS = 31, SUNDAY = 6, ON = 1 << 24 };

static const char *const days[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};

static int32_t alarms[MAX];
static int screen, count, chosen;   /* chosen: the alarm on the screen, or NEW */
static int rows, row[MAX], time[MAX], onoff[MAX], end[MAX];   /* a row, its text, its switch and the part that turns it */
static int add, time_row, repeat_row, delete_row;
static int hour, minute, half;      /* the wheels; half: 0 on a 24-hour clock */
static charm_action_t confirm;
static charm_row_style_t style;

static int minute_of(int32_t alarm) { return alarm & 0xffff; }
static int days_of(int32_t alarm) { return alarm >> 16 & EVERY_DAY; }

static const char *time_text(char *to, int32_t alarm)
{
    char *end = charm_time_of_day(to, minute_of(alarm));
    charm_add_text(end, sys_info(INFO_CLOCK_24H) == 1 ? "" : minute_of(alarm) < 12 * 60 ? " AM" : " PM");
    return to;
}

static const char *days_text(char *to, int32_t alarm)
{
    int set = days_of(alarm), n = 0;
    if (!set) return "Once";
    if (set == EVERY_DAY) return "Every Day";
    if (set == WEEKDAYS) return "Weekdays";
    if (set == EVERY_DAY - WEEKDAYS) return "Weekends";
    for (int i = 0; i <= SUNDAY; i++) {
        if (set == EVERY_DAY - (1 << i)) {   /* six names don't fit */
            charm_add_text(charm_add_text(to, "All but "), days[i]);
            return to;
        }
    }
    char *end = to;
    for (int i = 0; i <= SUNDAY; i++) {
        if (!(set >> i & 1)) continue;
        if (n++) end = charm_add_text(end, ", ");
        for (int j = 0; j < 3; j++) *end++ = days[i][j];
        *end = 0;
    }
    return to;
}

/* ---- Screens ---- */

static int start(int next)
{
    screen = next;
    rows = add = time_row = repeat_row = delete_row = 0;
    ui_clean(UI_ROOT);
    return next;
}

static void show_on(int i)
{
    ui_set(onoff[i], P_CHECKED, !!(alarms[i] & ON));
    ui_set(time[i], P_TEXT_COLOR, alarms[i] & ON ? MUSE_CHARM_ON_SURFACE : MUSE_CHARM_ON_SURFACE_VARIANT);
}

static void show_list(void)
{
    char text[40];
    start(LIST);
    if (!count) {
        add = charm_message("No alarms yet.", "Add Alarm").button;
        return;
    }
    int list = charm_list("Alarm");
    for (; rows < count; rows++) {
        int32_t alarm = alarms[rows];
        charm_action_t r = charm_row(list, style, time_text(text, alarm));
        onoff[rows] = charm_row_switch(r, 0);
        charm_row_detail(r, days_text(text, alarm));
        ui_set(r.label, P_TEXT_FONT, FONT_HEADLINE);
        row[rows] = r.button;
        time[rows] = r.label;
        end[rows] = charm_row_split(r, style);
        show_on(rows);
    }
    if (count < MAX) {
        charm_group(list);
        charm_action_t r = charm_row(list, style, "Add Alarm");
        charm_row_icon(r, MUSE_CHARM_ICON_ADD);
        add = r.button;
    }
}

static void show_alarm(void)
{
    char text[40];
    start(ALARM);
    int list = charm_list("Alarm");
    charm_action_t r = charm_row(list, style, "Time");
    charm_row_detail(r, time_text(text, alarms[chosen]));
    time_row = r.button;
    r = charm_row(list, style, "Repeat");
    charm_row_detail(r, days_text(text, alarms[chosen]));
    repeat_row = r.button;
    charm_group(list);
    r = charm_row(list, style, "Delete");
    charm_row_icon(r, MUSE_CHARM_ICON_DELETE);
    delete_row = r.button;
}

static void show_repeat(void)
{
    start(REPEAT);
    int list = charm_list("Repeat");
    for (; rows <= SUNDAY; rows++) {
        charm_action_t r = charm_row(list, style, days[rows]);
        onoff[rows] = charm_row_switch(r, days_of(alarms[chosen]) >> rows & 1);
        row[rows] = r.button;
    }
}

static void show_time(void)
{
    char options[60 * 3];
    int h24 = sys_info(INFO_CLOCK_24H) == 1, at = chosen == NEW ? 7 * 60 : minute_of(alarms[chosen]);
    start(TIME);
    int picker = charm_box(0, 240, 240), left = h24 ? -36 : -68;
    charm_numbers(options, !h24, h24 ? 23 : 12);
    hour = charm_wheel(picker, left, "hr", options, FONT_DISPLAY);
    charm_numbers(options, 0, 59);
    minute = charm_wheel(picker, left + (h24 ? 72 : 66), "min", options, FONT_DISPLAY);
    half = h24 ? 0 : charm_wheel(picker, 64, "", "AM\nPM", FONT_HEADLINE);
    if (half) {
        ui_set(half, P_INFINITE, 0);
        ui_set(half, P_SELECTED, at / 60 / 12);
    }
    ui_set(hour, P_SELECTED, h24 ? at / 60 : (at / 60 + 11) % 12);
    ui_set(minute, P_SELECTED, at % 60);
    confirm = charm_confirm(picker);
}

/* ---- Changes ---- */

/* What the charm has now: it turns an alarm off that rings once. True: something changed. */
static int refresh(void)
{
    int32_t kept[MAX];
    int n = sys_alarms_kept(kept, sizeof kept), changed = 0;
    if (n < 0) return 0;
    for (int i = 0; i < n; i++) {
        changed |= kept[i] != alarms[i];
        alarms[i] = kept[i];
    }
    count = n;
    return changed;
}

/* Puts alarm in the chosen one's place, in order of time; none: only removes it. False: it isn't kept, and the screen says so. */
static int change(const int32_t *alarm)
{
    refresh();
    if (chosen == NEW ? count == MAX : chosen >= count) {   /* changed elsewhere meanwhile */
        show_list();
        return 0;
    }
    if (alarm && chosen != NEW && minute_of(*alarm) == minute_of(alarms[chosen])) {
        alarms[chosen] = *alarm;
        alarm = 0;
    } else if (chosen != NEW) {
        count--;
        for (int i = chosen; i < count; i++) alarms[i] = alarms[i + 1];
    }
    if (alarm) {
        chosen = count++;
        for (; chosen && minute_of(alarms[chosen - 1]) > minute_of(*alarm); chosen--) alarms[chosen] = alarms[chosen - 1];
        alarms[chosen] = *alarm;
    }
    int err = sys_alarms(alarms, count * (int)sizeof *alarms);
    if (!err) return 1;
    refresh();
    start(FAILED);
    charm_message(err == ERR_LIMIT ? "Not saved. Stop a timer or stopwatch, then try again." : "Not saved. Restart the charm, then try again.", 0);
    return 0;
}

static void set_time(void)
{
    int h = ui_get(hour, P_SELECTED), at;
    if (half) h = (h + 1) % 12 + 12 * ui_get(half, P_SELECTED);
    at = h * 60 + ui_get(minute, P_SELECTED);
    int32_t alarm = at | (chosen == NEW ? 0 : days_of(alarms[chosen]) << 16) | ON;
    if (change(&alarm)) show_alarm();
}

static void set_day(int day)
{
    int32_t alarm = (alarms[chosen] ^ 1 << (16 + day)) | ON;
    if (change(&alarm)) ui_set(onoff[day], P_CHECKED, days_of(alarm) >> day & 1);
}

static void set_on(int i)
{
    int32_t alarm = alarms[i] ^ ON;
    chosen = i;
    if (change(&alarm)) show_on(i);
}

static void add_alarm(void)
{
    if (count == MAX) return;
    chosen = NEW;
    show_time();
}

/* ---- The app ---- */

static int clock_known(void)
{
    return sys_time() && sys_zone_offset(-1, (int)(sys_time() / 60000)) != ERR_NOT_FOUND;
}

static void tick(void)
{
    if (screen == WAITING) {
        if (clock_known()) show_list();
    } else if (screen == LIST && refresh()) {
        for (int i = 0; i < rows; i++) show_on(i);
    }
}

static void open_first(void)
{
    refresh();
    if (clock_known()) {
        show_list();
    } else {
        start(WAITING);
        charm_message("The time isn't set yet. See Settings, Date & Time.", 0);
    }
}

static void back(void)
{
    if (screen == REPEAT || (screen == TIME && chosen != NEW)) show_alarm();
    else if (screen == ALARM || screen == TIME || screen == FAILED) show_list();
    else sys_exit();
}

static void tapped(int button)
{
    if (button == add) add_alarm();
    else if (button == time_row) show_time();
    else if (button == repeat_row) show_repeat();
    else if (button == delete_row) {
        if (change(0)) show_list();
    } else if (screen == TIME && button == confirm.button) set_time();
    for (int i = 0; i < rows; i++) {
        if (screen == REPEAT && button == row[i]) {
            set_day(i);
        } else if (screen == LIST && button == end[i]) {
            set_on(i);
        } else if (screen == LIST && button == row[i]) {
            chosen = i;
            show_alarm();
        } else {
            continue;
        }
        return;
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    sys_frame_rate(0);
    style = charm_row_style();
    open_first();
    sys_timer(TICK, 1000, 1);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b), tap = charm_tap(type, a, b);
    if (charm_back(type, a, button)) back();
    else if (type == EV_TIMER) tick();
    else if (type == EV_SCREEN && a == 1) sys_timer(TICK, 1000, 1);
    else if (type == EV_SCREEN) sys_timer_stop(TICK);
    else if (button == BUTTON_PRIMARY && screen == LIST) add_alarm();
    else if (button == BUTTON_PRIMARY && screen == TIME) set_time();
    else if (tap) tapped(tap);
}
