/* Preview the two quota windows with a clearly labelled sample on the bench. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.6\",\"name\":\"clawdmeter\",\"title\":\"Clawdmeter\","
                "\"description\":\"Preview Claude and Codex usage limits with sample data.\","
                "\"icon\":\"chart\",\"color\":\"orange\",\"uses\":[\"battery\"]}");

enum { CLAUDE, CODEX };
enum { GREEN = 0x97b975, AMBER = 0xffbb66, RED = 0xff8376, INK = 0x191c1a };

typedef struct {
    int minutes, used, remaining;
} window_t;

typedef struct {
    int card, percent, name, reset, fill, marker;
} meter_t;

static meter_t meters[2];
static int provider, saved, load, changed, dim, battery, face, clock_label, status;
static charm_action_t selector;

static int box(int parent, int w, int h, int color, int radius)
{
    int obj = ui_create(W_OBJ, parent);
    ui_set(obj, P_WIDTH, charm_px(w));
    ui_set(obj, P_HEIGHT, charm_px(h));
    ui_set(obj, P_RADIUS, charm_px(radius));
    ui_set(obj, P_BORDER_WIDTH, 0);
    ui_set(obj, P_BG_COLOR, color);
    ui_set(obj, P_BG_OPA, 255);
    ui_set(obj, P_PAD_ALL, 0);
    ui_set(obj, P_SCROLLABLE, 0);
    ui_set(obj, P_CLICKABLE, 0);
    return obj;
}

static int caption(int card, int font, int side, int y)
{
    int l = charm_label(card, font, 0);
    ui_align(l, side, charm_px(side == ALIGN_LEFT_MID ? 9 : -9), charm_px(y));
    return l;
}

static meter_t meter(int y)
{
    meter_t m;
    m.card = box(UI_ROOT, 216, 72, INK, 12);
    ui_align(m.card, ALIGN_CENTER, 0, charm_px(y));
    m.percent = caption(m.card, FONT_48, ALIGN_LEFT_MID, -18);
    m.name = caption(m.card, FONT_BODY, ALIGN_RIGHT_MID, -18);
    m.reset = caption(m.card, FONT_BODY, ALIGN_LEFT_MID, 23);
    ui_set(m.reset, P_TEXT_COLOR, 0xc3c4bc);
    int track = box(m.card, 198, 10, 0x373936, 4);
    ui_align(track, ALIGN_CENTER, 0, charm_px(5));
    m.fill = box(track, 1, 10, GREEN, 4);
    ui_align(m.fill, ALIGN_LEFT_MID, 0, 0);
    m.marker = box(m.card, 2, 14, 0xf0efe8, 1);
    return m;
}

static char *number(char *out, int n)
{
    if (n >= 100) *out++ = '0' + n / 100;
    if (n >= 10) *out++ = '0' + n / 10 % 10;
    *out++ = '0' + n % 10;
    return out;
}

static void show_meter(meter_t m, window_t w)
{
    int elapsed = w.minutes - w.remaining;
    int color = w.used >= 100 ? RED : w.used * w.minutes > 100 * elapsed ? AMBER : GREEN;
    char percent[6] = {0};
    *number(percent, w.used) = '%';
    char reset[32] = "Resets in ";
    char *p = reset + 10;
    int days = w.remaining >= 1440;
    int unit = days ? 1440 : 60;
    p = number(p, w.remaining / unit);
    *p++ = days ? 'd' : 'h';
    *p++ = ' ';
    p = number(p, w.remaining % unit / (days ? 60 : 1));
    *p = days ? 'h' : 'm';
    ui_set_text(m.name, P_TEXT, w.minutes == 10080 ? "Weekly" : "Current");
    ui_set_text(m.percent, P_TEXT, percent);
    ui_set_text(m.reset, P_TEXT, reset);
    ui_set(m.fill, P_WIDTH, charm_px(198) * w.used / 100);
    ui_set(m.fill, P_BG_COLOR, color);
    ui_align(m.marker, ALIGN_LEFT_MID, charm_px(9) + charm_px(196) * elapsed / w.minutes, charm_px(5));
}

static void draw(void)
{
    static const window_t sample[][2] = {
        {{300, 29, 142}, {10080, 12, 9030}},
        {{300, 78, 120}, {10080, 48, 3900}}
    };
    ui_set(selector.button, P_HIDDEN, dim);
    ui_set_text(selector.label, P_TEXT, provider == CLAUDE ? "Claude" : "Codex");
    ui_set(face, P_HIDDEN, dim);
    int color = provider == CLAUDE ? 0xeb9266 : 0x82c8e9;
    cv_fill(face, 0);
    cv_rect(face, 8, 14, 56, 38, 0, color);
    for (int x = 14; x <= 48; x += 34) {
        cv_rect(face, x, 6, 10, 10, 0, color);
        cv_rect(face, x, 52, 10, 8, 0, color);
        cv_rect(face, x + 3, 25, 6, provider == CLAUDE ? 10 : 5, 0, INK);
    }
    cv_rect(face, 31, 37, 10, 5, 0, INK);
    for (int i = 0; i < 2; i++) {
        ui_set(meters[i].card, P_HIDDEN, dim);
        if (!dim) show_meter(meters[i], sample[provider][i]);
    }
    ui_set_text(status, P_TEXT, "Preview  ·  UTC");
    ui_set(status, P_TEXT_COLOR, dim ? 0x656565 : color);
    ui_align(status, ALIGN_CENTER, 0, charm_px(dim ? 19 : 100));
    ui_set(clock_label, P_TEXT_COLOR, dim ? 0x656565 : MUSE_CHARM_ON_SURFACE);
    ui_align(clock_label, ALIGN_CENTER, 0, charm_px(dim ? -12 : -95));
}

static void tick(void)
{
    gadget_reading_t r;
    sys_ambient(battery > 0 && dev_read(battery, &r, sizeof r) >= 0 && r.count > DEV_BATTERY_USB && r.v[DEV_BATTERY_USB] > 0);
    int64_t now = sys_time();
    char text[] = "--:--";
    if (now) {
        int minutes = now / 60000 % 1440;
        text[0] = '0' + minutes / 600;
        text[1] = '0' + minutes / 60 % 10;
        text[3] = '0' + minutes % 60 / 10;
        text[4] = '0' + minutes % 10;
    }
    ui_set_text(clock_label, P_TEXT, text);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    battery = dev_find(DEV_BATTERY);
    ui_set(UI_ROOT, P_BG_COLOR, 0);
    face = ui_create(W_CANVAS, UI_ROOT);
    ui_set(face, P_WIDTH, 72);
    ui_set(face, P_HEIGHT, 66);
    ui_align(face, ALIGN_CENTER, charm_px(-88), charm_px(-95));
    clock_label = charm_label(UI_ROOT, FONT_48, -95);
    selector = charm_action(77, -95, 77, 0);
    meters[0] = meter(-32);
    meters[1] = meter(45);
    status = charm_label(UI_ROOT, FONT_BODY, 100);
    load = state_local_load(&saved, sizeof saved);
    sys_timer(1, 15000, 1);
    tick();
    draw();
}

GADGET_EXPORT(on_event) void on_event(int type, int a, int b)
{
    if (type == EV_TIMER) tick();
    else if (type == EV_UI && a == selector.button && b == UI_CLICKED) {
        provider = !provider;
        changed = 1;
        state_local_save(&provider, sizeof provider);
        draw();
    } else if (type == EV_DONE && a == load && !changed && b == sizeof saved && (saved == CLAUDE || saved == CODEX)) {
        provider = saved;
        draw();
    } else if (type == EV_SCREEN) {
        dim = a == 2;
        draw();
    } else if ((type == EV_GESTURE && a == GESTURE_RIGHT) ||
               (type == EV_BUTTON && a == BUTTON_SECONDARY && b == BTN_UP)) {
        sys_exit();
    }
}
