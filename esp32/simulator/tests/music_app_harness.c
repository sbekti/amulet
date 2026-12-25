/* The Music app (apps/music/music.c) on this LVGL, worked by a finger (charm_app_sim.h). The music device is a stand-in.
 * "flow" walks through the app and what each tap asks for; any other scene draws one screen to a PPM and answers >ui? on
 * stdin (tools/amulet/test_ui.py). */
#undef NDEBUG
#include "charm_app_sim.h"

void on_start(void);
void on_event(int32_t type, int32_t a, int32_t b);
void on_frame(int32_t now_ms);

/* ---- The music device ---- */

typedef struct { int32_t t_ms, count; float v[8]; } reading_t;
enum { PLAYING, SONG, SONGS, PROGRESS, LENGTH, HERE, SHUFFLED, REPEATED };
static float s_music[8] = { [LENGTH] = 225 };
static bool s_ready, s_open;
static char s_names[8192];
static int s_songs;        /* in the shown folder */
static const char *s_in;   /* that folder */
static char s_song[96];    /* the one that plays */
static const char *s_artist = "";
static const char *s_song_in;
static char s_asked[64];   /* the last action */
static void *s_read_into;
static const char *s_read;

static void changed(void) { if (s_open) muse_apps_post(GADGET_EV_DEV_EVENT, 1, 0); }

int32_t dev_find(const char *name) { assert(!strcmp(name, "music")); return 1; }
int32_t dev_open(int32_t dev, int32_t rate) { assert(dev == 1 && !rate && !s_open); s_open = true; return 0; }
int32_t dev_close(int32_t dev) { assert(dev == 1 && s_open); s_open = false; return 0; }
int32_t dev_read(int32_t dev, void *out, int32_t size)
{
    assert(dev == 1 && size >= (int32_t)sizeof(reading_t));
    if (!s_ready) return GADGET_ERR_NOT_FOUND;
    reading_t r = { .count = 8 };
    memcpy(r.v, s_music, sizeof(s_music));
    memcpy(out, &r, sizeof(r));
    return 8;
}
/* The shown folder. */
static void show(const char *in, const char *lines, int songs)
{
    snprintf(s_names, sizeof(s_names), "%s\n%s", in, lines);
    s_in = in;
    s_songs = songs;
    bool here = s_music[SONG] && !strcmp(in, s_song_in);
    if (!s_music[SONG]) s_music[SONGS] = (float)songs;
    s_music[HERE] = here ? s_music[SONG] : 0;
}
#define MAIN_LINES "8\nAlbums/\nRecordings/\nAnother Song\nCafe del Mar\n" \
                   "A Song With a Very Long Title That Goes On (Live in Concert)\nMorning Light\nNight Drive\nRiver\n"
static void open_folder(int folder)
{
    if (!strcmp(s_in, "Second Album")) show("Albums", "2\nFirst Album, a Long Name for a Folder/\nSecond Album/\n", 0);
    else if (!folder) show("", MAIN_LINES, 6);
    else if (!strcmp(s_in, "Albums")) show("Second Album", "3\n01 - Opening\n02 - Middle\n03 - Finale\n", 3);
    else if (folder == 1) show("Albums", "2\nFirst Album, a Long Name for a Folder/\nSecond Album/\n", 0);
    else show("Recordings", "0\n", 0);
}
/* The song'th song's line in the folder that plays, which is the shown one here. */
static void name_song(int song)
{
    const char *at = s_names;
    for (int skip = s_songs - song + 1, i = (int)strlen(s_names) - 1; i > 0; i--) {
        if (s_names[i - 1] == '\n' && !--skip) { at = s_names + i; break; }
    }
    snprintf(s_song, sizeof(s_song), "%.*s", (int)strcspn(at, "\n"), at);
}

int32_t dev_call(int32_t dev, int32_t action, const void *params, int32_t len, const char *text)
{
    static const char *const NAMES[] = { "play", "pause", "seek", "volume", "open", "skip", "shuffle", "repeat" };
    float value = 0;
    assert(dev == 1 && action >= 0 && action < 8 && !*text);
    assert(len == (action == 1 || action == 3 ? 0 : (int32_t)sizeof(value)));   /* as the firmware checks it */
    if (len) memcpy(&value, params, sizeof(value));
    snprintf(s_asked, sizeof(s_asked), "%s %.0f", NAMES[action], value);
    if (action == 0) {
        assert(value >= 1 && value <= s_songs);
        if (value != s_music[HERE]) s_music[PROGRESS] = 0;
        s_music[PLAYING] = 1;
        s_music[SONG] = s_music[HERE] = value;
        s_music[SONGS] = (float)s_songs;
        s_song_in = s_in;
        name_song((int)value);
    }
    if (action == 4) open_folder((int)value);
    if (action == 5) {
        s_music[PLAYING] = 1;
        s_music[SONG] += value;
        if (s_music[REPEATED] == 1) s_music[SONG] = s_music[SONG] < 1 ? s_music[SONGS] : s_music[SONG] > s_music[SONGS] ? 1 : s_music[SONG];
        assert(s_music[SONG] >= 1 && s_music[SONG] <= s_music[SONGS]);
        if (s_music[HERE]) s_music[HERE] = s_music[SONG], name_song((int)s_music[SONG]);
        else if (value) snprintf(s_song, sizeof(s_song), "Skipped %+.0f", value);
    }
    if (action == 1) s_music[PLAYING] = 0;
    if (action == 2) s_music[PROGRESS] = value;
    if (action == 6) s_music[SHUFFLED] = value, s_music[SONG] = value ? 1 : s_music[HERE];
    if (action == 7) s_music[REPEATED] = value;
    if (action != 3) changed();
    return 0;
}
/* Stand-in covers, darkened and patterned as the player's (muse_music_cover.c). */
static enum { NO_COVER, SUNSET, WHITE } s_cover;
static void art(int x, int y, int *r, int *g, int *b)
{
    int d = (x - 120) * (x - 120) + (y - 104) * (y - 104);
    *r = 250 - y / 4, *g = 120 - y / 3 + x / 8, *b = 90 + y / 2;
    if (d < 58 * 58) *r = 255, *g = 214, *b = 120;
    if (y > 150 + (x * 7 % 90) / 6) *r = 40, *g = 30 + y / 8, *b = 90;
    if (s_cover == WHITE) *r = *g = *b = 255;
}
static int s_covers;
int32_t ui_image_load(int32_t obj, const char *path)
{
    assert(!strcmp(path, "/music/cover"));
    s_covers++;
    if (s_cover) {
        static const uint8_t PATTERN[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        image_t *img = image_new(240, 240, false);
        uint16_t *px = (uint16_t *)img->dsc.data;
        for (int i = 0; i < 240 * 240; i++) {
            int r, g, b, p = PATTERN[i / 240 & 3][i & 3] * 16;
            art(i % 240, i / 240, &r, &g, &b);
            px[i] = (uint16_t)(((r * 77 >> 3) + p) >> 8 << 11 | ((g * 77 >> 2) + p) >> 8 << 5 | ((b * 77 >> 3) + p) >> 8);
        }
        assert(!image_attach(obj_arg(obj), img));
        lv_image_set_antialias(obj_arg(obj)->obj, false);
    }
    muse_apps_post(GADGET_EV_UI, obj, s_cover ? GADGET_UI_LOADED : GADGET_UI_LOAD_FAILED);
    return 0;
}
static int s_fps, s_frames;
int32_t sys_frame_rate(int32_t fps) { s_fps = fps; return 0; }
/* What a loud song's notes might be, or silence in a pause. */
static uint8_t s_bars[19];
static void *s_bars_into;
int32_t file_read(const char *path, int32_t offset, void *buf, int32_t size)
{
    if (!strcmp(path, "/music/bars")) {
        static const uint8_t LOUD[19] = { 72, 90, 96, 81, 68, 74, 88, 70, 57, 63, 76, 60, 48, 55, 66, 50, 38, 42, 30 };
        assert(size == sizeof(s_bars) && !offset && !s_bars_into);
        for (int i = 0; i < 19; i++) s_bars[i] = s_music[PLAYING] ? LOUD[i] * (s_frames % 20 ? 3 : 4) / 4 : 0;
        s_frames++;
        s_bars_into = buf;
        muse_apps_post(GADGET_EV_DONE, 8, size);
        return 8;
    }
    bool song = !strcmp(path, "/music/song");
    assert((song || !strcmp(path, "/music/folder")) && !offset && !s_read_into);
    static char about[200];
    snprintf(about, sizeof(about), "%s\n%s\n", s_song, s_artist);
    s_read = song ? about : s_names;
    assert(size >= (int32_t)strlen(s_read));
    s_read_into = buf;
    muse_apps_post(GADGET_EV_DONE, 7, (int)strlen(s_read));
    return 7;
}
/* ---- Working it ---- */

static void app_passes(int ms)
{
    static int waited;
    if (!s_fps || (waited += ms) < 1000 / s_fps) return;
    waited = 0;
    on_frame(0);
}
static void app_event(int type, int a, int b)
{
    if (type == GADGET_EV_DONE && a == 8) {
        memcpy(s_bars_into, s_bars, sizeof(s_bars));
        s_bars_into = NULL;
    } else if (type == GADGET_EV_DONE) {
        memcpy(s_read_into, s_read, strlen(s_read));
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
#define ICON_SHUFFLE "\xEE\x81\x83"
#define ICON_REPEAT "\xEE\x81\x80"
enum { SEEK_Y = 166, SEEK_X0 = 60, SEEK_X1 = 420 };

static void card(int songs)
{
    s_music[SONGS] = (float)songs;
    s_music[SONG] = s_music[HERE] = s_music[PLAYING] = s_music[PROGRESS] = 0;
    s_song[0] = 0;
    s_ready = true;
    changed();
    run(600);
}
static void some_songs(void)
{
    show("", MAIN_LINES, 6);
    card(6);
}
static void many_songs(void)
{
    static char lines[8000] = "130\n";
    char *p = lines + 4;
    for (int i = 0; i < 100; i++) p += sprintf(p, "Track %03d with a rather long file name\n", i + 1);
    show("", lines, 100);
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
    show("", "0\n", 0);
    card(0);
    see("There are no songs yet. Add MP3 files or folders to the card.");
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
    see("Another Song");
    tap(ICON_NEXT);
    asked("skip 1");
    see("2 of 6");
    see("Cafe del Mar");
    tap(ICON_PREVIOUS);
    asked("skip -1");
    tap(ICON_PAUSE);
    asked("pause 0");
    tap(ICON_PLAY);
    asked("skip 0");
    key(GADGET_BUTTON_PRIMARY);
    asked("pause 0");
    run(400);
    key(GADGET_BUTTON_PRIMARY);
    asked("skip 0");
    run(400);
    key(GADGET_BUTTON_PRIMARY);
    asked("pause 0");
    key(GADGET_BUTTON_PRIMARY);   /* twice: the next song */
    asked("skip 1");
    run(400);
    tap(ICON_PREVIOUS);
    asked("skip -1");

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

    s_artist = "Someone";   /* its tag says more */
    s_cover = SUNSET;
    tap(ICON_NEXT);
    asked("skip 1");
    run(600);
    see("Someone");
    assert(!shows("2 of 6"));
    s_artist = "";
    s_cover = NO_COVER;
    tap(ICON_PREVIOUS);
    asked("skip -1");
    see("1 of 6");

    tap(ICON_REPEAT);
    asked("repeat 1");
    tap(ICON_PREVIOUS);   /* around */
    asked("skip -1");
    see("6 of 6");
    tap(ICON_NEXT);
    asked("skip 1");
    see("1 of 6");
    tap(ICON_REPEAT);
    asked("repeat 2");
    tap(ICON_PREVIOUS);
    asked("");
    tap(ICON_REPEAT);
    asked("repeat 0");
    tap(ICON_NEXT);
    asked("skip 1");
    see("2 of 6");
    int covers = s_covers;
    tap(ICON_SHUFFLE);
    asked("shuffle 1");
    see("1 of 6");
    see("Cafe del Mar");
    tap(ICON_SHUFFLE);
    asked("shuffle 0");
    see("2 of 6");
    assert(s_covers == covers);   /* the same song */
    tap(ICON_PREVIOUS);
    asked("skip -1");

    /* The analyser: one swipe on, and one back. It moves only while there is sound to show. */
    press(360, 440, 120, 440);
    see("Another Song");
    assert(!shows(ICON_PAUSE) && s_fps == 20);
    int frames = s_frames;
    run(1000);
    assert(s_frames >= frames + 15);
    s_artist = "Someone";
    s_music[SONG] = s_music[HERE] = 2;   /* the next song */
    strcpy(s_song, "Cafe del Mar");
    changed();
    run(100);
    see("Cafe del Mar");
    see("Someone");
    s_artist = "";
    key(GADGET_BUTTON_PRIMARY);
    asked("pause 0");
    run(3000);
    assert(!s_fps);
    run(400);
    key(GADGET_BUTTON_PRIMARY);
    asked("skip 0");
    assert(s_fps == 20);
    key(GADGET_BUTTON_SECONDARY);
    see(ICON_PAUSE);
    assert(!s_fps);
    press(360, 440, 120, 440);
    swipe_back();
    tap(ICON_PREVIOUS);
    asked("skip -1");

    tap(ICON_VOLUME);
    asked("volume 0");
    swipe_back();
    see("Albums");
    see(ICON_PLAY);
    tap("Another Song");   /* the current one: only its player */
    asked("");
    see("1 of 6");
    s_music[SONG] = s_music[HERE] = 6;   /* the songs went on */
    strcpy(s_song, "River");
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
    press(240, 300, 240, 200);
    tap("A Song With a Very Long Title That Goes On (Liv...");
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

    /* Folders: down two, back up beside where it was, and a song that goes on from another folder. */
    for (int i = 0; i < 3; i++) press(240, 120, 240, 420);
    tap("Albums");
    asked("open 1");
    see("Albums");
    see("A Song With a Very Long Title That Go...");   /* what plays, from here too */
    tap("Second Album");
    asked("open 2");
    see("Second Album");
    tap("02 - Middle");
    asked("play 2");
    see("2 of 3");
    see("02 - Middle");
    swipe_back();
    asked("");
    key(GADGET_BUTTON_SECONDARY);   /* the left button, one level up */
    asked("open 0");
    see("Albums");
    see("02 - Middle");
    tap(ICON_PLAY);
    asked("");
    see("2 of 3");
    tap(ICON_NEXT);
    asked("skip 1");
    see("Skipped +1");
    see("3 of 3");
    swipe_back();
    swipe_back();
    asked("open 0");
    see("Music");
    see("Skipped +1");
    tap("Recordings");
    asked("open 2");
    see("No songs here");
    swipe_back();
    asked("open 0");
    assert(!s_exited);

    card(-1);   /* pulled out */
    see("Try Again");
    s_ready = false;
    key(GADGET_BUTTON_PRIMARY);   /* the message's button */
    many_songs();
    see("First 100 of 130");
    strcpy(s_names, "\n1234\nA Song\n");
    s_songs = 1;
    card(-1);
    s_ready = false;
    tap("Try Again");
    card(1);
    see("First 1 of 1234");
    card(-1);
    s_ready = false;
    tap("Try Again");
    many_songs();
    for (int i = 0; i < 60; i++) press(240, 440, 240, 60);
    tap("Track 100 with a rather long file name");
    asked("play 100");
    see("100 of 100");
    see("Track 100 with a rather long file name");
    for (int i = 0; i < 20; i++) {
        swipe_back();
        tap("Track 100 with a rather long file name");
    }
    key(GADGET_BUTTON_SECONDARY);
    see("Track 100 with a rather long file name");
    swipe_back();
    assert(s_exited);
}

static void scene(const char *name)
{
    if (!strcmp(name, "music-reading")) return;
    if (!strcmp(name, "music-no-card")) { card(-1); return; }
    if (!strcmp(name, "music-empty")) { show("", "0\n", 0); card(0); return; }
    if (!strcmp(name, "music-many")) { many_songs(); return; }
    some_songs();
    if (!strcmp(name, "music")) return;
    if (!strcmp(name, "music-shuffled")) s_music[SHUFFLED] = 1, s_music[REPEATED] = 2;
    if (!strcmp(name, "music-cover") || !strcmp(name, "music-cover-white")) {
        s_cover = name[11] ? WHITE : SUNSET;
        s_artist = "The Example Orchestra and Friends";
    }
    if (!strcmp(name, "music-folders") || !strcmp(name, "music-elsewhere")) {
        if (name[6] == 'e') tap("Another Song"), swipe_back();
        tap("Albums");
        if (name[6] == 'f') tap("Second Album");
        return;
    }
    if (!strcmp(name, "music-long")) press(240, 300, 240, 200);
    tap(!strcmp(name, "music-long") ? "A Song With a Very Long Title That Goes On (Liv..." : "Another Song");
    s_music[PROGRESS] = 35;
    run(600);
    if (!strcmp(name, "music-paused")) tap(ICON_PAUSE);
    if (!strcmp(name, "music-current")) swipe_back();
    if (!strcmp(name, "music-bars")) s_artist = "The Example Orchestra", changed(), run(100), press(360, 440, 120, 440), run(400);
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
