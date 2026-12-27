/* The Recorder app (apps/recorder/recorder.c) on this LVGL, worked by a finger (charm_app_sim.h). The recorder device is a stand-in.
 * "flow" walks through the app and what each tap asks for; any other scene draws one screen for tools/amulet/test_ui.py. */
#undef NDEBUG
#include <math.h>

#include "charm_app_sim.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);
void on_frame(int32_t now_ms);

/* ---- The recorder device ---- */

typedef struct { int32_t t_ms, count; float v[5]; } reading_t;
enum { STATE, SECONDS, LENGTH, RECORDINGS, LEVEL };
enum { IDLE, RECORDING, PAUSED, PLAYING, HELD };
static float s_device[5];
static uint32_t s_ready_at;
static bool s_ready = true, s_open, s_guest;
static char s_list[1100], s_asked[64];
static int s_fps;
static bool s_old;   /* firmware before 1.15 */
static void *s_read_into;

static void changed(void) { if (s_open) muse_apps_post(GADGET_EV_DEV_EVENT, 1, 0); }
int32_t dev_find(const char *name) { assert(!strcmp(name, "recorder")); return 1; }
int32_t dev_open(int32_t dev, int32_t rate) { assert(dev == 1 && !rate && !s_open); s_open = true; changed(); return 0; }
int32_t dev_close(int32_t dev) { assert(dev == 1 && s_open); s_open = false; return 0; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    assert(dev == 1 && size >= (int32_t)sizeof(reading_t));
    if (!s_ready) return GADGET_ERR_NOT_FOUND;
    reading_t r = { .count = 5 };
    memcpy(r.v, s_device, sizeof(s_device));
    memcpy(out, &r, sizeof(r));
    return 5;
}
int32_t dev_action(int32_t dev, const char *name) { assert(dev == 1 && !strcmp(name, "rename")); return s_old ? GADGET_ERR_NOT_FOUND : 6; }
int32_t dev_call(int32_t dev, int32_t action, const void *params, int32_t len, const char *text)
{
    static const char *const NAMES[] = { "record", "pause", "stop", "play", "seek", "delete", "rename" };
    float value = 0;
    assert(dev == 1 && action >= 0 && action < 7 && len == (action == 4 ? 4 : 0));
    if (len) memcpy(&value, params, sizeof(value));
    snprintf(s_asked, sizeof(s_asked), action == 4 ? "%s %.1f" : "%s", NAMES[action], value);
    if (*text) snprintf(s_asked, sizeof(s_asked), "%s %s", NAMES[action], text);
    if (s_guest) return GADGET_ERR_BUSY;
    int state = (int)s_device[STATE];
    if (action == 0) {
        if (state != PAUSED) s_device[SECONDS] = 0;
        s_device[STATE] = RECORDING;
    } else if (action == 1) {
        s_device[STATE] = state == RECORDING ? PAUSED : state == PLAYING ? HELD : state;
    } else if (action == 2) {
        if (state == RECORDING || state == PAUSED) {
            char before[1024];
            snprintf(before, sizeof(before), "%.1000s", s_list);
            snprintf(s_list, sizeof(s_list), "Recording_20261226-140503\t%d\n%s", (int)s_device[SECONDS], before);
            s_device[RECORDINGS]++;
        }
        s_device[STATE] = IDLE;
    } else if (action == 3) {
        if (*text) s_device[SECONDS] = 0;
        s_device[LENGTH] = 2530;
        s_device[STATE] = PLAYING;
    } else if (action == 4) {
        s_device[SECONDS] = value;
    } else if (action == 6) {   /* the keyboard takes the screen */
        return 0;
    } else {
        char *at = strstr(s_list, text), *end = strchr(at, '\n') + 1;
        memmove(at, end, strlen(end) + 1);
        s_device[RECORDINGS]--;
        s_device[STATE] = IDLE;
    }
    if (action == 2 || action == 5) {   /* the card takes a moment */
        s_ready = false;
        s_ready_at = s_now + 150;
    }
    changed();
    return 0;
}
int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    assert(!strcmp(path, "/recorder/list") && !offset && size >= (int32_t)strlen(s_list));
    s_read_into = buf;
    muse_apps_post(GADGET_EV_DONE, 5, (int)strlen(s_list));
    return 5;
}
int32_t ui_plot_bars(int32_t o, int32_t columns, const void *heights, int32_t len, const void *colors, int32_t colors_len)
{
    assert(!gadget_ui_plot_bars(NULL, o, columns, heights, (uint32_t)len, colors, (uint32_t)colors_len));
    return 0;
}
int32_t sys_frame_rate(int32_t fps) { s_fps = fps; return 0; }
int32_t sys_zone_offset(int32_t zone, int32_t minute) { (void)zone, (void)minute; return 0; }
int64_t sys_time(void) { return 0; }

static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_DONE && b > 0) memcpy(s_read_into, s_list, (size_t)b);
    on_event(type, a, b);
}
static void app_passes(int ms)
{
    static int since, frame;
    if (s_device[STATE] == RECORDING || s_device[STATE] == PLAYING) s_device[SECONDS] += (float)ms / 1000;
    if (s_ready_at && s_now >= s_ready_at) {
        s_ready_at = 0;
        s_ready = true;
        changed();
    }
    since += ms;
    if (!s_fps || since < 1000 / s_fps) return;
    since = 0;
    /* Words, with pauses between them. */
    float word = fabsf(sinf((float)frame / 7)), syllable = fabsf(sinf((float)frame * 1.7f));
    s_device[LEVEL] = frame++ % 23 > 17 ? 2 : 15 + 75 * word * (0.4f + 0.6f * syllable);
    on_frame((int32_t)s_now);
}

/* ---- Working it ---- */

#define PAUSE "\xEE\x80\xB4"
#define PLAY "\xEE\x80\xB7"
#define DELETE "\xEE\xA1\xB2"
#define CHECK "\xEE\x97\x8A"
#define CLOSE "\xEE\x97\x8D"
#define TWO "Recording_20261226-091200\t38\nRecording_20261225-173045\t2530\n"

static void open_app(void)
{
    view_open();
    on_start();
    run(300);
}
static void have(const char *list, int count)
{
    strcpy(s_list, list);
    s_device[RECORDINGS] = (float)count;
}
static void asked(const char *what)
{
    if (strcmp(s_asked, what)) fprintf(stderr, "asked: %s, not %s\n", s_asked, what);
    assert(!strcmp(s_asked, what));
    s_asked[0] = 0;
}
static void swipe_back(void) { press(120, 330, 380, 330); }

static void flow(void)
{
    /* No card, then one. */
    s_device[RECORDINGS] = -1;
    open_app();
    see("Insert a microSD card formatted as FAT32.");
    have("", 0);
    tap("Try Again");
    run(300);
    see("Recorder");
    assert(!s_asked[0] && !s_fps);

    /* Record with the finger, pause, go on, stop with the button. */
    press(240, 215, 240, 215);
    asked("record");
    see("Recording");
    assert(s_fps);
    run(3000);
    see("00:03");
    tap(PAUSE);
    asked("pause");
    see("Paused");
    assert(!s_fps);
    run(2000);
    see("00:03");
    tap(PLAY);
    asked("record");
    run(9000);
    see("00:13");
    app_event(GADGET_EV_SCREEN, 0, 0);
    assert(!s_fps);
    run(2000);
    app_event(GADGET_EV_SCREEN, 1, 0);
    assert(s_fps);
    key(GADGET_BUTTON_PRIMARY);
    asked("stop");
    run(200);
    see("Dec 26");
    see("2:05 PM");
    assert(!s_fps);

    /* Record again, with the button and stop with the finger; leaving goes on. */
    key(GADGET_BUTTON_PRIMARY);
    asked("record");
    press(120, 188, 380, 188);   /* a swipe over Stop doesn't press it */
    assert(s_exited && !s_asked[0]);
    s_exited = false;
    have(TWO, 2);
    press(240, 188, 240, 188);
    asked("stop");
    run(200);

    /* Play one, move in it, and delete it after all. */
    press(240, 400, 240, 200);
    tap("9:12 AM");
    asked("play Recording_20261226-091200");
    run(4000);
    see("00:04 / 42:10");
    tap(MUSE_CHARM_ICON_FORWARD_10);
    run(1000);
    assert(!strncmp(s_asked, "seek 14", 7));
    tap(MUSE_CHARM_ICON_REPLAY_10);
    tap(MUSE_CHARM_ICON_REPLAY_10);
    asked("seek 0.0");
    press(240, 180, 340, 180);   /* the bar: a drag isn't a swipe */
    assert(!strncmp(s_asked, "seek ", 5) && !s_exited);
    key(GADGET_BUTTON_PRIMARY);
    asked("pause");
    see(PLAY);
    key(GADGET_BUTTON_PRIMARY);
    asked("play");
    tap(MUSE_CHARM_ICON_EDIT);
    asked("rename Recording_20261226-091200");
    tap(DELETE);
    asked("pause");
    see("Delete this recording?");
    see("Dec 26");
    see("9:12 AM");
    tap(CLOSE);
    see(MUSE_CHARM_ICON_FORWARD_10);
    tap(DELETE);
    key(GADGET_BUTTON_SECONDARY);
    see(MUSE_CHARM_ICON_FORWARD_10);
    tap(DELETE);
    tap(CHECK);
    asked("delete Recording_20261226-091200");
    run(200);
    see("5:30 PM");   /* the list, where it was */
    assert(!shows("9:12 AM"));

    /* A guest is told so by the charm; nothing changes here. */
    s_guest = true;
    key(GADGET_BUTTON_PRIMARY);
    see("5:30 PM");
    s_guest = false;

    /* Opened again while it records. */
    on_event(GADGET_EV_DEV_EVENT, 1, 0);
    swipe_back();
    assert(s_exited);
    view_close();
    s_open = s_exited = false;
    s_device[STATE] = RECORDING;
    s_device[SECONDS] = 61;
    open_app();
    see("Recording");
    see("01:01");
    view_close();
}

#define LONG "Interview with the neighbors about the new playground, the trees and the parking behind the school"

static void scene(const char *name)
{
    const char *of = name + 8;
    s_clock_24h = false;
    have(TWO "Recording_20261224-080000\t3725\nRecording\t5\n", 4);
    if (!strcmp(of, "-empty")) have("", 0);
    if (!strcmp(of, "-no-card")) s_device[RECORDINGS] = -1;
    if (!strncmp(of, "-named", 6)) have("Recording_20261226-091200 Team meeting\t38\nRecording_20261225-173045\t2530\n", 2);
    if (!strncmp(of, "-long", 5)) have("Recording_20261226-091200 " LONG "\t38\nRecording_20261225-173045\t2530\n", 2);
    if (!strcmp(of, "-reading")) s_ready = false;
    open_app();
    if (!strcmp(of, "-more")) press(240, 400, 240, 120);
    if (!strcmp(of, "-live") || !strcmp(of, "-paused")) {
        key(GADGET_BUTTON_PRIMARY);
        s_device[SECONDS] = 747;
        run(4000);
        if (!strcmp(of, "-paused")) tap(PAUSE);
    }
    if (!strcmp(of, "-named-player")) tap("Team meeting"), run(1000);
    if (!strcmp(of, "-long-player") || !strcmp(of, "-long-delete")) tap("Dec 26, 9:12 AM"), run(1000);
    if (!strcmp(of, "-long-delete")) tap(DELETE);
    if (!strcmp(of, "-player") || !strcmp(of, "-delete")) {
        press(240, 400, 240, 200);
        tap("5:30 PM");
        s_device[SECONDS] = 190;
        run(1000);
        if (!strcmp(of, "-delete")) tap(DELETE);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    if (!strcmp(argv[1], "flow")) {
        s_clock_24h = false;
        flow();
        puts("ok");
        return 0;
    }
    assert(argc == 3);
    scene(argv[1]);
    view_answer(argv[2]);
    return 0;
}
