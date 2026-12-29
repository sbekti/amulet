/* Level (apps/level) on charm_app_sim.h. "flow" tilts it. Any other scene draws one screen for tools/amulet/test_ui.py. */
#undef NDEBUG
#include <math.h>

#include "charm_app_sim.h"

void on_start(void);
void on_frame(int32_t now_ms);
void on_event(int32_t type, int32_t a, int32_t b);
static void app_event(int type, int a, int b) { on_event(type, a, b); }
static int s_fps, s_awake, s_reads = 1;
static float s_up[3] = { 0, 0, 1 };
int32_t sys_frame_rate(int32_t fps) { s_fps = fps; return 0; }
void sys_keep_awake(int32_t on) { s_awake = on; }
int32_t dev_find(const char *name) { return !strcmp(name, "tilt") ? 3 : -1; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    struct { int32_t t_ms, count; float v[8]; } r = { (int32_t)s_now, 3, { s_up[0], s_up[1], s_up[2] } };
    assert(dev == 3 && size == sizeof(r));
    if (!s_reads) return GADGET_ERR_NOT_FOUND;
    memcpy(out, &r, sizeof(r));
    return 3;
}
int32_t dev_action(int32_t dev, const char *name) { (void)dev, (void)name; return -1; }
int32_t dev_call(int32_t dev, int32_t action, const void *p, int32_t len, const char *t) { (void)dev, (void)action, (void)p, (void)len, (void)t; return -1; }
int32_t state_local_save(const void *d, int32_t n) { (void)d, (void)n; return -1; }
int32_t ui_plot_bars(int32_t plot, int32_t columns, const void *heights, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_bars(NULL, plot, columns, heights, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
}
static void app_passes(int ms)
{
    static int since;
    since += ms;
    if (!s_fps || since < 1000 / s_fps) return;
    since = 0;
    on_frame((int32_t)s_now);
}

/* Tilted from flat by `degrees`, toward `turn` from the screen's top, clockwise as seen. */
static void tilted(float degrees, float turn)
{
    float t = degrees / 57.29578f, a = turn / 57.29578f;
    s_up[0] = sinf(t) * sinf(a);
    s_up[1] = sinf(t) * cosf(a);
    s_up[2] = cosf(t);
    run(1500);
}

static void app_open(void)
{
    view_open();
    on_start();
    run(200);
}

static void flow(void)
{
    s_reads = 0;
    app_open();
    assert(!shows("0.0°"));
    key(GADGET_BUTTON_PRIMARY);   /* nothing to set yet */
    s_reads = 1;
    run(400);
    see("0.0°");
    see("Tap to set zero");
    assert(s_awake == 2 && s_fps == 30);
    run(4000);
    assert(!shows("Tap to set zero"));

    tilted(3.4f, 30);
    see("3.4°");
    tilted(45, 0);
    see("45.0°");       /* still the flat view */
    tilted(60, 0);
    see("0.0°");        /* on edge, upright */
    tilted(45, 0);
    see("0.0°");        /* it stays there */
    tilted(90, -6.2f);
    see("6.2°");
    tilted(90, 93);
    see("3.0°");        /* on its side, for a screen that doesn't turn */

    press(240, 300, 240, 300);
    see("0.0°");
    see("Zero is set here");
    tilted(90, 91);
    see("2.0°");
    key(GADGET_BUTTON_PRIMARY);
    see("1.0°");
    assert(!shows("Zero is set here"));
    press(240, 300, 240, 300);
    see("Zero is set here");
    tilted(90, 44);
    key(GADGET_BUTTON_PRIMARY);
    key(GADGET_BUTTON_PRIMARY);
    tilted(90, 46);
    see("2.0°");        /* past 45, where the next edge begins */
    tilted(2, 0);
    see("2.0°");        /* the other view starts from the real zero */
    assert(!shows("Zero is set here"));
    tilted(170, 0);     /* face down, past the edge view: drawn no more */

    tilted(5, 0);
    run(110000);
    assert(s_awake == 2);
    run(12000);
    assert(!s_awake);   /* nobody moves it */
    tilted(8, 0);
    assert(s_awake == 2);

    s_reads = 0;
    run(2500);
    see("No reading from the motion sensor. Restart the charm.");
    assert(!s_awake && !s_fps);
    press(240, 300, 240, 300);
    press(150, 240, 400, 240);
    assert(s_exited);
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
    if (!strcmp(argv[1], "level-failed")) s_reads = 0;
    app_open();
    run(4200);
    if (!strcmp(argv[1], "level")) tilted(5.4f, 40);
    if (!strcmp(argv[1], "level-far")) tilted(30, 180);
    if (!strcmp(argv[1], "level-edge")) tilted(90, -6.2f);
    if (!strcmp(argv[1], "level-edge-steep")) tilted(90, 41);
    if (!strcmp(argv[1], "level-edge-green")) tilted(90, 0.2f);
    if (!strcmp(argv[1], "level-zero")) {
        tilted(4, 0);
        press(240, 300, 240, 300);
        run(500);
    }
    view_answer(argv[2]);
    return 0;
}
