/* Sampler (apps/sampler) on charm_app_sim.h. "flow" works it with a finger. Any other scene draws one screen for
 * tools/amulet/test_ui.py. */
#undef NDEBUG
#include "charm_app_sim.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);
static void app_event(int type, int a, int b) { on_event(type, a, b); }
static void app_passes(int ms) { (void)ms; }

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
int32_t ui_image_set(int32_t obj, const void *data, int32_t len) { return gadget_ui_image_set(NULL, obj, data, (uint32_t)len); }
int32_t ui_plot_levels(int32_t plot, int32_t columns, const void *levels, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_levels(NULL, plot, columns, levels, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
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

static void flow(void)
{
    app_open();
    see("Sampler");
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
    press(240, 400, 240, 100);      /* a scroll plays nothing */
    press(240, 400, 240, 100);
    press(240, 400, 240, 100);
    assert(s_played == 4);
    tap("Whistle");
    assert(s_played == 5);
    press(20, 240, 260, 240);       /* beside the pads: only the charm keeps a swipe from the pad under its start */
    assert(s_exited && s_played == 5);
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
    if (!strcmp(argv[1], "sampler-muted")) {
        s_refuse = GADGET_ERR_DENIED;
        tap("Startup");
    }
    if (!strcmp(argv[1], "sampler-end")) for (int i = 0; i < 4; i++) press(240, 400, 240, 100);
    view_answer(argv[2]);
    return 0;
}
