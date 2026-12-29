/* Movement (apps/movement) on charm_app_sim.h. "flow" lets someone walk by. Any other scene draws one screen for
 * tools/amulet/test_ui.py. */
#undef NDEBUG
#include <math.h>

#define CHARM_APP_FRAMES
#include "charm_app_sim.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);

enum { STARTS, RUNS, NO_WIFI, TOO_FEW, BINS = 52, ROW_MS = 133 };
static struct { int32_t state, row; uint8_t levels[BINS]; } s_heard, *s_into;
static float s_walks;   /* 0 to 1 */
static int s_reads;

int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    assert(!strcmp(path, "/sensing/levels") && !offset && size == sizeof(s_heard) && !s_into);
    s_into = buf;
    s_reads++;
    muse_apps_post(GADGET_EV_DONE, 5, size);
    return 5;
}
static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_DONE && a == 5) {
        if (s_heard.state == RUNS) s_heard.row = (int32_t)(s_now / ROW_MS);
        float t = s_heard.row * ROW_MS / 1000.0f;
        for (int i = 0; i < BINS; i++) {
            float still = 0.05f + 0.05f * sinf(i * 1.7f + s_heard.row * 2.3f);
            float walks = 0.45f + 0.45f * sinf(i * 0.33f + t * 3.1f) * sinf(i * 0.17f - t * 2.2f);
            s_heard.levels[i] = (uint8_t)(255 * fmaxf(0, still * (1 - s_walks) + walks * s_walks));
        }
        memcpy(s_into, &s_heard, sizeof(s_heard));
        s_into = NULL;
    }
    on_event(type, a, b);
}
int32_t ui_plot_levels(int32_t plot, int32_t columns, const void *levels, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_levels(NULL, plot, columns, levels, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
}
/* charm.h's, which this app doesn't call */
int32_t dev_find(const char *name) { (void)name; return -1; }
int32_t dev_action(int32_t dev, const char *name) { (void)dev, (void)name; return -1; }
int32_t dev_call(int32_t dev, int32_t action, const void *p, int32_t len, const char *t) { (void)dev, (void)action, (void)p, (void)len, (void)t; return -1; }
int32_t state_local_save(const void *d, int32_t n) { (void)d, (void)n; return -1; }

static void goes(int state, float walks, int ms)
{
    s_heard.state = state;
    s_walks = walks;
    run(ms);
}

static void flow(void)
{
    view_open();
    on_start();
    goes(STARTS, 0, 1000);
    see("Listening");
    goes(RUNS, 0, 3000);
    see("Still");
    goes(RUNS, 0.6f, 500);
    see("Movement");
    goes(RUNS, 0, 1000);
    see("Movement");      /* for a moment, so it doesn't flicker */
    run(1500);
    see("Still");
    goes(TOO_FEW, 0, 2000);
    see("Still");         /* a short gap is nobody's concern */
    run(1500);
    see("Your router answers too rarely. Go closer to it.");
    goes(RUNS, 0, 500);
    see("Still");
    goes(NO_WIFI, 0, 300);
    see("Connect to Wi-Fi first. Movement shows in how your router's signal arrives.");
    int reads = s_reads;
    run(1000);
    assert(s_reads > reads);   /* it notices when Wi-Fi is back */
    goes(STARTS, 0, 300);
    see("Listening");
    goes(RUNS, 0, 6000);
    key(GADGET_BUTTON_SECONDARY);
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
    view_open();
    on_start();
    goes(STARTS, 0, 300);
    if (!strcmp(argv[1], "movement-no-wifi")) goes(NO_WIFI, 0, 300);
    if (!strcmp(argv[1], "movement-few")) goes(TOO_FEW, 0, 4000);
    if (!strcmp(argv[1], "movement-still")) goes(RUNS, 0, 6000);
    if (!strcmp(argv[1], "movement")) goes(RUNS, 0, 2600), goes(RUNS, 0.5f, 700), goes(RUNS, 1, 1700);
    view_answer(argv[2]);
    return 0;
}
