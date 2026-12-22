/* The Music app (apps/music/music.c) on this LVGL, worked by a finger (charm_app_sim.h). The music device is a stand-in.
 * "flow" walks through the app and what each tap asks for; any other scene draws one screen to a PPM and answers >ui? on
 * stdin (tools/amulet/test_ui.py). */
#undef NDEBUG
#include "charm_app_sim.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);

/* ---- The music device ---- */

typedef struct { int32_t t_ms, count; float v[8]; } reading_t;
enum { PLAYING, SONG, SONGS, PROGRESS, LENGTH };
static float s_music[5] = { [LENGTH] = 225 };
static bool s_ready, s_open;
static char s_names[8192];
static char s_asked[64];   /* the last action */
static void *s_read_into;

static void changed(void) { if (s_open) muse_apps_post(GADGET_EV_DEV_EVENT, 1, 0); }

int32_t dev_find(const char *name) { assert(!strcmp(name, "music")); return 1; }
int32_t dev_open(int32_t dev, int32_t rate) { assert(dev == 1 && !rate && !s_open); s_open = true; return 0; }
int32_t dev_close(int32_t dev) { assert(dev == 1 && s_open); s_open = false; return 0; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    assert(dev == 1 && size >= (int32_t)sizeof(reading_t));
    if (!s_ready) return GADGET_ERR_NOT_FOUND;
    reading_t r = { .count = 5 };
    memcpy(r.v, s_music, sizeof(s_music));
    memcpy(out, &r, sizeof(r));
    return 5;
}
int32_t dev_call(int32_t dev, int32_t action, const void *params, int32_t len, const char *text)
{
    static const char *const NAMES[] = { "play", "pause", "seek", "volume" };
    float value = 0;
    assert(dev == 1 && action >= 0 && action < 4 && !*text);
    assert(len == (action == 1 || action == 3 ? 0 : (int32_t)sizeof(value)));   /* as the firmware checks it */
    if (len) memcpy(&value, params, sizeof(value));
    snprintf(s_asked, sizeof(s_asked), "%s %.0f", NAMES[action], value);
    if (action == 0) {
        assert(value >= 1 && value <= s_music[SONGS]);
        if (value != s_music[SONG]) s_music[PROGRESS] = 0;
        s_music[PLAYING] = 1;
        s_music[SONG] = value;
    }
    if (action == 1) s_music[PLAYING] = 0;
    if (action == 2) s_music[PROGRESS] = value;
    if (action != 3) changed();
    return 0;
}
int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    assert(!strcmp(path, "/music") && !offset && size >= (int32_t)strlen(s_names) && !s_read_into);
    s_read_into = buf;
    muse_apps_post(GADGET_EV_DONE, 7, (int)strlen(s_names));
    return 7;
}
/* ---- Working it ---- */

static void app_passes(int ms) { (void)ms; }
static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_DONE) {
        memcpy(s_read_into, s_names, strlen(s_names));
        s_read_into = NULL;
    }
    on_event(type, a, b);
}

static void asked(const char *what)
{
    if (strcmp(s_asked, what)) {
        fprintf(stderr, "asked \"%s\", not \"%s\"\n", s_asked, what);
        abort();
    }
    s_asked[0] = '\0';
}
static lv_obj_t *label_of(lv_obj_t *in, const char *text)
{
    if (lv_obj_check_type(in, &lv_label_class) && !strcmp(lv_label_get_text(in), text)) return in;
    for (uint32_t i = 0; i < lv_obj_get_child_count(in); i++) {
        lv_obj_t *o = label_of(lv_obj_get_child(in, i), text);
        if (o) return o;
    }
    return NULL;
}
static void swipe_back(void) { press(120, 440, 360, 440); }
#define ICON_PLAY "\xEE\x80\xB7"
#define ICON_PAUSE "\xEE\x80\xB4"
#define ICON_NEXT "\xEE\x81\x84"
#define ICON_PREVIOUS "\xEE\x81\x85"
#define ICON_VOLUME "\xEE\x81\x90"
enum { SEEK_Y = 166, SEEK_X0 = 60, SEEK_X1 = 420 };

static void card(int songs)
{
    s_music[SONGS] = (float)songs;
    s_music[SONG] = s_music[PLAYING] = s_music[PROGRESS] = 0;
    s_ready = true;
    changed();
    run(600);
}
static void some_songs(void)
{
    strcpy(s_names, "Another Song\nCafe del Mar\nA Song With a Very Long Title That Goes On (Live in Concert)\n"
                    "Morning Light\nNight Drive\nRiver\n");
    card(6);
}
static void many_songs(void)
{
    char *p = s_names;
    for (int i = 0; i < 100; i++) p += sprintf(p, "Track %03d with a rather long file name\n", i + 1);
    card(130);
}

static void flow(void)
{
    see("Reading your card...");
    card(-1);
    see("Your charm can't read a card. Insert a microSD card formatted as FAT32.");
    s_ready = false;
    tap("Try Again");
    see("Reading your card...");
    assert(s_open);
    card(0);
    see("There are no songs yet. Add MP3 files to the card's main folder.");
    s_ready = false;
    tap("Try Again");
    some_songs();
    see("Music");
    see("Another Song");
    assert(!shows(ICON_PLAY));
    key(GADGET_BUTTON_PRIMARY);   /* nothing chosen: nothing to play */
    asked("");

    tap("Another Song");
    asked("play 1");
    see("1 of 6");
    see(ICON_PAUSE);
    tap(ICON_PREVIOUS);   /* disabled on the first */
    asked("");
    tap(ICON_NEXT);
    asked("play 2");
    see("2 of 6");
    tap(ICON_PREVIOUS);
    asked("play 1");
    tap(ICON_PAUSE);
    asked("pause 0");
    tap(ICON_PLAY);
    asked("play 1");
    key(GADGET_BUTTON_PRIMARY);
    asked("pause 0");
    run(400);
    key(GADGET_BUTTON_PRIMARY);
    asked("play 1");
    run(400);
    key(GADGET_BUTTON_PRIMARY);
    asked("pause 0");
    key(GADGET_BUTTON_PRIMARY);   /* twice: the next song */
    asked("play 2");
    run(400);
    tap(ICON_PREVIOUS);
    asked("play 1");

    /* A tap and a drag on the bar, the drag not taken for the swipe back; also at its lower edge. */
    press((SEEK_X0 + SEEK_X1) / 2, SEEK_Y, (SEEK_X0 + SEEK_X1) / 2, SEEK_Y);
    asked("seek 50");
    press(SEEK_X0 + 90, SEEK_Y + 25, SEEK_X0 + 270, SEEK_Y + 25);
    asked("seek 75");
    see("2:48");
    s_finger = (lv_point_t){ SEEK_X0 + 90, SEEK_Y };   /* the time follows the finger */
    s_down = true;
    run(100);
    s_finger.x = SEEK_X0 + 180;
    run(100);
    see("1:52");
    s_down = false;
    run(600);
    asked("seek 50");
    see("1 of 6");
    press(SEEK_X1 - 5, SEEK_Y, 470, SEEK_Y);
    asked("seek 100");
    press(SEEK_X0 + 90, SEEK_Y, 5, SEEK_Y);
    asked("seek 0");
    s_music[PROGRESS] = 40;   /* and it follows the song */
    run(1100);
    assert(lv_slider_get_value(lv_obj_get_child(s_root, 2)) == 400);
    see("1:30");
    see("3:45");

    tap(ICON_VOLUME);
    asked("volume 0");
    swipe_back();
    see("Music");
    see(ICON_PLAY);
    tap("Another Song");   /* the current one: only its player */
    asked("");
    see("1 of 6");
    s_music[SONG] = 6;   /* the songs went on */
    changed();
    run(100);
    see("River");
    tap(ICON_NEXT);
    asked("");
    swipe_back();
    press(240, 420, 240, 120);
    tap("Morning Light");
    asked("play 4");
    swipe_back();
    see("Morning Light");
    see("Night Drive");

    /* The icon stays with its text as a drag along the row scrolls the list, also beside a name that doesn't fit. */
    press(240, 120, 240, 420);
    tap("A Song With a Very Long Title That Go...");
    asked("play 3");
    swipe_back();
    lv_obj_t *icon = label_of(s_root, ICON_PLAY), *row = lv_obj_get_parent(icon);
    int top = row->coords.y1;
    int in_row_x = icon->coords.x1 - row->coords.x1, in_row_y = icon->coords.y1 - top;
    s_finger = (lv_point_t){ 380, row->coords.y1 + 50 };
    s_down = true;
    for (int i = 0; i < 12; i++, s_finger.y -= 5) run(20);
    assert(row->coords.y1 < top);
    assert(icon->coords.x1 - row->coords.x1 == in_row_x && icon->coords.y1 - row->coords.y1 == in_row_y);
    s_down = false;
    run(600);

    card(-1);   /* pulled out */
    see("Try Again");
    s_ready = false;
    tap("Try Again");
    many_songs();
    see("First 100 songs");
    for (int i = 0; i < 60; i++) press(240, 440, 240, 60);
    tap("Track 100 with a rather long file n...");
    asked("play 100");
    see("100 of 100");
    for (int i = 0; i < 20; i++) {
        swipe_back();
        tap("Track 100 with a rather long fil...");   /* less room beside its icon */
    }
    key(GADGET_BUTTON_SECONDARY);
    see("Track 100 with a rather long fil...");
    swipe_back();
    assert(s_exited);
}

static void scene(const char *name)
{
    if (!strcmp(name, "music-reading")) return;
    if (!strcmp(name, "music-no-card")) { card(-1); return; }
    if (!strcmp(name, "music-empty")) { card(0); return; }
    if (!strcmp(name, "music-many")) { many_songs(); return; }
    some_songs();
    if (!strcmp(name, "music")) return;
    tap(!strcmp(name, "music-long") ? "A Song With a Very Long Title That Go..." : "Another Song");
    s_music[PROGRESS] = 35;
    if (!strcmp(name, "music-paused")) tap(ICON_PAUSE);
    if (!strcmp(name, "music-current")) swipe_back();
    run(1100);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    view_open();
    on_start();
    run(300);
    if (strcmp(argv[1], "flow")) {
        assert(argc == 3);
        scene(argv[1]);
        view_answer(argv[2]);
        return 0;
    }
    flow();
    view_close();
    printf("ok\n");
    return 0;
}
