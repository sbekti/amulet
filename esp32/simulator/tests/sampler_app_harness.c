/* Sampler (apps/sampler) on charm_app_sim.h. "flow" works it with a finger. Any other scene draws one screen for
 * tools/amulet/test_ui.py. */
#undef NDEBUG
#include "charm_app_sim.h"

void on_start(void);
void on_frame(int32_t now_ms);
void on_event(int32_t type, int32_t a, int32_t b);
void on_stop(int32_t reason);
static void app_event(int type, int a, int b) { on_event(type, a, b); }
static int s_fps;
int32_t sys_frame_rate(int32_t fps) { s_fps = fps; return 0; }
static void app_passes(int ms)
{
    static int since;
    since += ms;
    if (!s_fps || since < 1000 / s_fps) return;
    since = 0;
    on_frame((int32_t)s_now);
}

/* ---- The charm's side ---- */

enum { CLIP_MS = 1000 };
static int s_op, s_played, s_refuse;        /* the sound that plays, or 0; how many did; what sound_play answers instead */
static uint32_t s_until;
static const void *s_sound;

static void clip_over(int result)
{
    if (s_op) muse_apps_post(GADGET_EV_DONE, s_op, result);
    s_op = 0;
}
int32_t sound_play(const void *data, int32_t len)
{
    static int next;
    assert(data && len > 0 && len <= 65536);
    if (s_refuse) return s_refuse;
    clip_over(1);
    s_sound = data;
    s_until = s_now + CLIP_MS;
    s_played++;
    return s_op = ++next;
}
void sound_stop(void) { clip_over(1); }
int32_t dev_find(const char *name) { (void)name; return -1; }
int32_t dev_action(int32_t dev, const char *name) { (void)dev, (void)name; return -1; }
int32_t dev_call(int32_t dev, int32_t action, const void *p, int32_t len, const char *t) { (void)dev, (void)action, (void)p, (void)len, (void)t; return -1; }
int32_t ui_plot_levels(int32_t plot, int32_t columns, const void *levels, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_levels(NULL, plot, columns, levels, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
}

/* The flash, which outlives the app. */
static struct {
    _Alignas(4) unsigned char state[256];
    int size, saves;
} s_flash;

int32_t ui_delete(int32_t obj) { assert(!gadget_ui_delete(NULL, obj)); return 0; }
int32_t state_local_save(const void *data, int32_t size)
{
    assert(size > 0 && size <= 256);
    memcpy(s_flash.state, data, (size_t)size);
    s_flash.size = size;
    muse_apps_post(GADGET_EV_DONE, 1000 + ++s_flash.saves, 0);
    return 1000 + s_flash.saves;
}
int32_t state_local_load(void *buf, int32_t size)
{
    int n = s_flash.size < size ? s_flash.size : size;
    memcpy(buf, s_flash.state, (size_t)n);
    muse_apps_post(GADGET_EV_DONE, 999, n ? n : GADGET_ERR_NOT_FOUND);
    return 999;
}

static void app_open(void)
{
    view_open();
    on_start();
    run(300);
}

/* The color beside a pad's name. */
static int color_by(const char *name)
{
    char selector[80];
    int x, y;
    snprintf(selector, sizeof(selector), "text=%s", name);
    assert(muse_ui_query_point(selector, &x, &y));
    lv_refr_now(NULL);
    return s_frame[(y + 16) * SIZE + x];
}
static bool lit(const char *name) { return color_by(name) != color_by(strcmp(name, "Startup") ? "Startup" : "DJ Horn"); }

static void spot(const char *name, int *x, int *y)
{
    char selector[80];
    snprintf(selector, sizeof(selector), "text=%s", name);
    see(name);
    assert(muse_ui_query_point(selector, x, y));
}
static void finger(const char *name, int ms)
{
    int x, y;
    spot(name, &x, &y);
    s_finger = (lv_point_t){ x, y };
    s_down = true;
    run(ms);
}
static void let_go(void)
{
    s_down = false;
    run(200);
}
/* Two pads side by side or one under the other, in reading order. */
static bool before(const char *first, const char *second)
{
    int x, y, x2, y2;
    spot(first, &x, &y);
    spot(second, &x2, &y2);
    return y < y2 || (y == y2 && x < x2);
}

static void reopen(void)
{
    on_stop(0);
    ui_clean(GADGET_UI_ROOT);
    on_start();
    run(300);
}

/* Held for 2 seconds, a pad takes the place of the one tapped next. */
static void moves(void)
{
    int played = s_played + 1;
    finger("DJ Horn", 1700);        /* a shorter hold plays, as a tap */
    let_go();
    assert(!shows("Move DJ Horn") && s_played == played);
    clip_over(0);
    run(1000);
    assert(!shows("Move DJ Horn"));
    finger("DJ Horn", 600);         /* nor is a scroll that begins late a hold */
    for (int i = 0; i < 10; i++) s_finger.y -= 8, run(30);
    run(2000);
    for (int i = 0; i < 10; i++) s_finger.y += 8, run(30);
    let_go();
    assert(!shows("Move DJ Horn") && s_played == played);
    assert(before("DJ Horn", "Startup") && before("Startup", "Modem"));
    finger("DJ Horn", 2300);
    see("Move DJ Horn");
    let_go();                       /* no tap on it */
    see("Move DJ Horn");
    assert(!s_flash.saves);
    key(GADGET_BUTTON_SECONDARY);   /* Back only gives up */
    assert(!s_exited && !shows("Move DJ Horn"));
    finger("DJ Horn", 2300);
    let_go();
    tap("Modem");
    assert(!shows("Move DJ Horn") && s_flash.saves == 1 && s_played == played);
    assert(before("Startup", "Modem") && before("Modem", "DJ Horn"));
    tap("DJ Horn");                 /* its sound went with it */
    assert(s_played == played + 1 && lit("DJ Horn"));
    clip_over(0);
    run(50);
    reopen();                       /* the order stays, and only a move writes it */
    assert(before("Startup", "Modem") && before("Modem", "DJ Horn") && s_flash.saves == 1);
    ((uint32_t *)(void *)s_flash.state)[2] = 0;   /* as if Startup were new: it goes where the build has it, second */
    reopen();
    assert(before("Modem", "Startup") && before("Startup", "DJ Horn"));
    s_flash.size = 3;               /* damaged: the build's order, which nothing writes over it */
    reopen();
    assert(before("DJ Horn", "Startup") && before("Startup", "Modem"));
    reopen();
    assert(s_flash.saves == 1 && s_flash.size == 3);
}

/* While a finger is on a pad, one color is behind all of it. */
static void presses(void)
{
    int x, y;
    spot("DJ Horn", &x, &y);
    finger("DJ Horn", 100);
    lv_refr_now(NULL);
    assert(s_frame[(y + 16) * SIZE + x] == s_frame[(y - 56 - 22) * SIZE + x - 22]);   /* under the name, and the icon's corner */
    let_go();
    clip_over(0);
    run(50);
}

static void flow(void)
{
    app_open();
    see("Sampler");
    presses();
    s_played = 0;
    assert(!lit("DJ Horn"));
    tap("DJ Horn");
    assert(s_played == 1 && lit("DJ Horn"));
    const void *horn = s_sound;
    tap("DJ Horn");                 /* from the top */
    assert(s_played == 2 && s_sound == horn && lit("DJ Horn"));
    tap("Modem");                   /* cuts in */
    assert(s_played == 3 && s_sound != horn && lit("Modem") && !lit("DJ Horn"));
    clip_over(0);                   /* its end */
    run(50);
    assert(!lit("Modem"));
    tap("Modem");
    key(GADGET_BUTTON_PRIMARY);
    assert(!s_op && !lit("Modem") && !s_exited);
    key(GADGET_BUTTON_PRIMARY);     /* nothing to stop */

    s_refuse = GADGET_ERR_BUSY;
    tap("Modem");
    assert(!lit("Modem") && !shows("Muted"));
    s_refuse = GADGET_ERR_DENIED;
    tap("Modem");
    see("Muted");
    assert(!shows("Modem"));
    tap("DJ Horn");
    see("Modem");
    see("Muted");
    run(3000);
    see("DJ Horn");
    s_refuse = 0;

    assert(lv_obj_get_child_count(s_root) == 2);    /* the list and its scroll indicator */
    press(150, 240, 400, 240);      /* a swipe from a pad is Back and plays nothing */
    assert(s_exited && s_played == 4);
    s_exited = false;
    press(150, 400, 150, 100);      /* nor does a scroll from one */
    press(150, 400, 150, 100);
    press(150, 400, 150, 100);
    assert(s_played == 4 && !shows("DJ Horn"));
    tap("Whistle");
    assert(s_played == 5);
    press(20, 240, 260, 240);       /* beside the pads: only the charm keeps a swipe from the pad under its start */
    assert(s_exited && s_played == 5);
    s_exited = false;
    press(240, 100, 240, 400);
    press(240, 100, 240, 400);
    press(240, 100, 240, 400);
    moves();
    view_close();
    printf("ok\n");
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    if (!strcmp(argv[1], "flow")) {
        flow();
        return 0;
    }
    assert(argc == 3);
    app_open();
    if (!strcmp(argv[1], "sampler-playing")) tap("Startup");
    if (!strcmp(argv[1], "sampler-move")) {
        finger("Modem", 2300);
        let_go();
    }
    if (!strcmp(argv[1], "sampler-muted")) {
        s_refuse = GADGET_ERR_DENIED;
        tap("Startup");
    }
    if (!strcmp(argv[1], "sampler-end")) for (int i = 0; i < 4; i++) press(240, 400, 240, 100);
    view_answer(argv[2]);
    return 0;
}
