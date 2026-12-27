/* Bounce, Nokia's game for Series 60 phones, for the owner's charm only: `amulet bounce` builds it from the owner's copy of the
 * game, whose levels, pictures and sounds never belong in this repository or the App Store. game.h has the rules. This file draws,
 * plays the sounds, reads the keys and saves. */
#include <math.h>
#include <string.h>
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.17\",\"name\":\"bounce\",\"title\":\"Bounce\",\"icon\":\"planet\",\"color\":\"red\","
                "\"description\":\"Roll and bounce through 21 levels.\"}");

#include BOUNCE_DATA
#include "game.h"

/* ---- How long things take ---- */

/* `amulet bounce --perf` logs it every 100 frames, in tenths of a ms a frame. >app.logs shows it. */
enum { PERF_TICKS, PERF_SCENE, PERF_COPY, PERF_LIVE, PERF_SHOW, PERF_PARTS };
#ifdef BOUNCE_PERF
static struct {
    int ms[PERF_PARTS], frames, since, slowest;
} perf;
#define MEASURE(part, work) do { int32_t began = sys_millis(); work; perf.ms[part] += sys_millis() - began; } while (0)

static void log_perf(int frame_ms)
{
    enum { FRAMES = 100 };
    static const char *const names[PERF_PARTS] = {" ticks ", " scene ", " copy ", " live ", " show "};
    if (frame_ms > perf.slowest) perf.slowest = frame_ms;
    if (++perf.frames < FRAMES) return;
    char text[160], *end = charm_add_text(text, "fps ");
    end = charm_add_number(end, FRAMES * 1000 / (sys_millis() - perf.since));
    for (int i = 0; i < PERF_PARTS; i++) end = charm_add_number(charm_add_text(end, names[i]), perf.ms[i] * 10 / FRAMES);
    end = charm_add_number(charm_add_text(end, " slowest "), perf.slowest);
    charm_add_number(charm_add_text(end, " objects "), page_count);
    sys_log(text);
    memset(&perf, 0, sizeof perf);
    perf.since = sys_millis();
}
#else
#define MEASURE(part, work) work
#define log_perf(frame_ms) ((void)(frame_ms))
#endif

/* ---- Pictures ----
 *
 * Everything is drawn at the original's size, a byte a pixel, and a W_PLOT shows it doubled: that goes straight into LVGL's buffer, in a
 * third of the time that a scaled canvas takes. The interpreter is slow and memcpy() is not, so pictures are copied in runs of
 * pixels, and what stands still is drawn once for each page, as in the original. */

enum { BAR_H = 40 };                                /* the bar over the camera's picture */

/* The camera shows the whole screen under the bar, or only the original's view. The rules don't know. */
enum { WIDE_W = 240, WIDE_H = 200, MOST_MARGIN = (WIDE_W - VIEW_W) / 2, MOST_SCENE_W = PAGE_W + 2 * MOST_MARGIN };
static int camera_w, camera_h, margin_x;            /* margin_x: how much more than the view it shows at each side */
enum { SCREEN_W = WIDE_W, SCREEN_H = BAR_H + WIDE_H };
static unsigned char frame_pixels[SCREEN_H * SCREEN_W], scene_pixels[WIDE_H * MOST_SCENE_W];

/* Where drawing goes: the first `width` pixels of rows that are `stride` apart. The first one is at (left, top) on the level. */
static struct {
    unsigned char *pixels;
    int stride, width, height, left, top;
} target;

static void draw_to(unsigned char *pixels, int stride, int width, int height)
{
    target.pixels = pixels;
    target.stride = stride;
    target.width = width;
    target.height = height;
}

static unsigned char *pixel_at(int x, int y) { return target.pixels + y * target.stride + x; }

static int minimum(int a, int b) { return a < b ? a : b; }
static int maximum(int a, int b) { return a > b ? a : b; }

static int remainder_of(int a, int b)               /* 0 to b - 1 */
{
    int r = a % b;
    return r < 0 ? r + b : r;
}

static void draw_run(int x, int y, int count, const unsigned char *from)
{
    int first = maximum(-x, 0), end = minimum(count, target.width - x);
    if (first < end) memcpy(pixel_at(x + first, y), from + first, (unsigned)(end - first));
}

static void draw(const picture_t *p, int x, int y)
{
    const unsigned char *from = p->pixels;
    const unsigned char *run = p->runs;
    for (int row = y; row < minimum(y + p->h, target.height); row++) {
        int count = run ? *run++ : 1;
        for (int at = x; count--; ) {
            if (run) at += *run++;
            int length = run ? *run++ : p->w;
            if (row >= 0) draw_run(at, row, length, from);
            from += length;
            at += length;
        }
    }
}

/* A row of a pattern that starts at (left, top) and repeats: once as it is, then what is there already, twice as much each time. */
static void draw_pattern_row(const picture_t *p, int x, int y, int end, int left, int top)
{
    const unsigned char *row = p->pixels + remainder_of(y - top, p->h) * p->w;
    unsigned char *to = pixel_at(x, y);
    int from = remainder_of(x - left, p->w), count = end - x, first = minimum(p->w - from, count);
    memcpy(to, row + from, (unsigned)first);
    memcpy(to + first, row, (unsigned)minimum(from, count - first));
    for (int done = p->w; done < count; done *= 2) memcpy(to + done, to, (unsigned)minimum(done, count - done));
}

/* Row `y` copied to those below it until `end`: each as the one `height` rows above. */
static void repeat_rows(int x, int y, int end_x, int end, int height)
{
    for (y += height; y < end; y++) memcpy(pixel_at(x, y), pixel_at(x, y - height), (unsigned)(end_x - x));
}

static void draw_pattern(const picture_t *p, int x, int y, int w, int h, int left, int top)
{
    int end_x = minimum(x + w, target.width), end_y = minimum(y + h, target.height);
    x = maximum(x, 0);
    y = maximum(y, 0);
    if (x >= end_x) return;
    for (int row = y; row < minimum(y + p->h, end_y); row++) draw_pattern_row(p, x, row, end_x, left, top);
    repeat_rows(x, y, end_x, end_y, p->h);
}

static void fill_run(int x, int y, int count, int color)
{
    int from = maximum(x, 0), end = minimum(x + count, target.width);
    if (from < end && y >= 0 && y < target.height) memset(pixel_at(from, y), color, (unsigned)(end - from));
}

static void fill(int x, int y, int w, int h, int color)
{
    for (int row = maximum(y, 0); row < minimum(y + h, target.height); row++) fill_run(x, row, w, color);
}

/* ---- Text ---- */

enum { TEXT_LEFT, TEXT_MIDDLE, TEXT_RIGHT };        /* what of the text is at x */

static const glyph_t *glyph_of(const font_t *font, char letter) { return &font->glyphs[letter - ' ']; }

static int text_width(const font_t *font, const char *text)
{
    int width = 0;
    while (*text) width += glyph_of(font, *text++)->advance;
    return width;
}

static void draw_glyph(const unsigned char *run, int x, int y, int height, int color)
{
    for (int end = y + height; y < end; y++) {
        int at = x;
        for (int count = *run++; count--; run += 2) {
            at += run[0];
            fill_run(at, y, run[1], color);
            at += run[1];
        }
    }
}

/* All edges first, so that none is over the letter beside it. Dark letters need none. */
static void draw_text(const font_t *font, int x, int baseline, int align, const char *text, int color)
{
    int left = x - FONT_MARGIN - text_width(font, text) * align / 2, top = baseline - font->baseline;
    int at = left;
    if (color != MENU_EDGE) for (const char *c = text; *c; at += glyph_of(font, *c++)->advance) draw_glyph(glyph_of(font, *c)->edge, at, top, font->height, MENU_EDGE);
    at = left;
    for (const char *c = text; *c; at += glyph_of(font, *c++)->advance) draw_glyph(glyph_of(font, *c)->body, at, top, font->height, color);
}

/* ---- Objects ---- */

static int is_fan(const object_t *o) { return o->type == SUCKER || o->type == BLOWER; }

/* 0x46c4: the machine is at one end. The sky where its air moves goes a little further. */
enum { FAN_END = 5 };

static void draw_fan(const object_t *o, int x, int y)
{
    const picture_t *machine = &pictures[(o->type == SUCKER ? PIC_SUCKER : PIC_BLOWER) + o->variant];
    int end = o->type == SUCKER ? FAN_END : 0, sideways = o->variant % 2, back = o->variant == 1 || o->variant == 2;
    fill(x - (sideways && back ? end : 0), y - (!sideways && back ? end : 0), o->w + (sideways ? end : 0), o->h + (sideways ? 0 : end), SKY);
    draw(machine, o->variant == 1 ? x + o->w - machine->w : x, o->variant == 2 ? y + o->h - machine->h : y);
}

static void draw_air(const object_t *o, int x, int y)
{
    enum { AIR_PICTURES = 3, WAYS = 4 };
    int first = (o->type == SUCKER ? PIC_SUCKER_AIR : PIC_BLOWER_AIR) + o->variant;
    const picture_t *air = &pictures[first + clock / FRAME_TICKS % AIR_PICTURES * WAYS];
    draw(air, o->variant == 3 ? x + o->w - air->w : x, o->variant == 0 ? y + o->h - air->h : y);
}

/* 0x10a34: now and then a star goes a quarter of the way around a bonus, and once all around when it is taken. */
static void draw_star(const object_t *o, int x, int y)
{
    enum { STEPS = 12, PAUSE = 75, RADIUS = 4 };    /* the original's pauses are random, 50 to 100 */
    const picture_t *star = &pictures[PIC_STAR];
    int step = o->gone ? (clock - o->gone_at) / FRAME_TICKS : (clock / FRAME_TICKS + o->x) % (STEPS + PAUSE);
    if (step >= STEPS) return;
    float angle = (float)(STEPS - step) * (float)M_PI / STEPS * (o->gone ? 2.0f : 0.5f);
    draw(star, x + (o->w - star->w) / 2 + (int)(cosf(angle) * RADIUS), y + (o->h - star->h) / 2 - (int)(sinf(angle) * RADIUS));
}

static void draw_bonus(const object_t *o, int x, int y)
{
    enum { GEM_PICTURES = 4 };
    if (!o->gone) draw(&pictures[o->variant ? PIC_LIFE : PIC_GEM + clock / FRAME_TICKS % GEM_PICTURES], x, y);
    else if (o == checkpoint) draw(&pictures[PIC_CHECKPOINT], x, y);
    else fill(x, y, o->w, o->h, SKY);
    draw_star(o, x, y);
}

/* 0x5e48 */
static void draw_slope(const object_t *o, const picture_t *p, int x, int y)
{
    int right = o->variant == 1 || o->variant == 2;   /* the side of its right angle */
    for (int row = maximum(-y, 0); row < minimum(o->h, target.height - y); row++) {
        int count = o->variant >= 2 ? row + 1 : o->h - row, from = right ? x + o->w - count : x;
        int edge = right ? from : from + count - 1;
        if (from >= target.width || from + count <= 0) continue;
        draw_pattern_row(p, maximum(from, 0), y + row, minimum(from + count, target.width), -target.left, -target.top);
        if (edge >= 0 && edge < target.width) *pixel_at(edge, y + row) = BLACK;
    }
}

/* What never changes. */
static void draw_still(const object_t *o)
{
    int x = o->x - target.left, y = o->y - target.top;
    switch (o->type) {
    case BRICK: draw_pattern(&pictures[PIC_BRICK], x, y, o->w, o->h, -target.left, -target.top); break;
    case RUBBER: draw_pattern(&pictures[PIC_RUBBER], x, y, o->w, o->h, -target.left, -target.top); break;
    case WATER: draw_pattern(&pictures[PIC_WATER], x, y, o->w, o->h, -target.left, -target.top); break;
    case BRICK_SLOPE: draw_slope(o, &pictures[PIC_BRICK], x, y); break;
    case RUBBER_SLOPE: draw_slope(o, &pictures[PIC_RUBBER], x, y); break;
    case SPIKE: draw(&pictures[PIC_SPIKE + o->variant], x, y); break;
    case BIGGER: draw(&pictures[PIC_BIGGER + o->variant], x, y); break;
    case SMALLER: draw(&pictures[PIC_SMALLER + o->variant], x, y); break;
    case INVERSE: draw(&pictures[PIC_INVERSE + o->variant], x, y); break;
    case HACCEL: draw(&pictures[PIC_HACCEL + o->variant], x, y); break;
    case VACCEL: draw(&pictures[PIC_VACCEL + o->variant], x, y); break;
    default: break;
    }
}

/* What moves or changes, over it. */
static void draw_live(const object_t *o)
{
    int x = o->x - target.left, y = o->y - target.top;
    switch (o->type) {
    case RING: draw(&pictures[(o->gone ? PIC_RING_DONE : PIC_RING) + o->variant], x, y); break;
    case BIG_RING: draw(&pictures[(o->gone ? PIC_BIG_RING_DONE : PIC_BIG_RING) + o->variant], x, y); break;
    case BONUS: draw_bonus(o, x, y); break;
    case SUCKER: case BLOWER: draw_air(o, x, y); break;
    case CONVEYOR: {                                /* 0x5bb8 */
        enum { BELT_PICTURES = 3, BELT_TICKS = 50 };
        int step = clock * BELT_PICTURES / BELT_TICKS % BELT_PICTURES;
        draw_pattern(&pictures[(o->variant ? PIC_CONVEYOR : PIC_CONVEYOR_BACK) + step], x, y, o->w, o->h, x, y);
        break;
    }
    case EXIT: {                                    /* 0x6994: the door slides up in its frame */
        picture_t door = pictures[PIC_EXIT];
        door.pixels += (int)exit_open * door.w;
        door.h = EXIT_H;
        draw(&door, x, y);
        break;
    }
    case MOVING_SPIKE: draw(&pictures[PIC_MOVING_SPIKE], x, y); break;
    case PLATFORM: draw(&pictures[PIC_PLATFORM], x, y); break;
    default: break;
    }
}

/* 0x13150: every other pixel of the ball shows the water. */
static void draw_water_over_ball(const object_t *o)
{
    const picture_t *p = &pictures[PIC_WATER];
    int x1 = maximum(maximum(pixel_x, o->x), target.left), x2 = minimum(minimum(pixel_x + ball_size, o->x + o->w), target.left + target.width);
    int y1 = maximum(maximum(pixel_y, o->y), target.top), y2 = minimum(minimum(pixel_y + ball_size, o->y + o->h), target.top + target.height);
    for (int y = y1; y < y2; y++) {
        const unsigned char *row = p->pixels + remainder_of(y, p->h) * p->w;
        for (int x = x1 + ((x1 + y) & 1); x < x2; x += 2) *pixel_at(x - target.left, y - target.top) = row[remainder_of(x, p->w)];
    }
}

/* What the ball goes through, over it (0x8588). */
static void draw_over_ball(const object_t *o)
{
    int x = o->x - target.left, y = o->y - target.top;
    if (o->type == WATER) draw_water_over_ball(o);
    if (o->type == RING) draw(&pictures[(o->gone ? PIC_RING_DONE_FRONT : PIC_RING_FRONT) + o->variant], x, y);
    if (o->type == BIG_RING) draw(&pictures[(o->gone ? PIC_BIG_RING_DONE_FRONT : PIC_BIG_RING_FRONT) + o->variant], x, y);
}

static int meets(const box_t *b, int x, int y, int w, int h) { return b->x1 < x + w && b->x2 > x && b->y1 < y + h && b->y2 > y; }

static int is_live(const object_t *o) { return o->type == EXIT || o->type == CONVEYOR || can_take(o) || is_fan(o) || moves(o); }

/* What the camera can see of this page, by their places in objects. */
static struct {
    int drawn, page_x, page_y, top;
    int live_count, over_count;
    short live[MAX_OBJECTS], over[MAX_OBJECTS];     /* what changes, what moves last; and what can be over the ball */
} scene;

static void set_camera(int width, int height)
{
    camera_w = width;
    camera_h = height;
    margin_x = (width - VIEW_W) / 2;
    scene.drawn = 0;
}

/* The camera's top: the page in its middle, but nothing over or under the level as long as it is high enough. */
static int camera_top(void)
{
    if (level_bottom - level_top <= camera_h) return (level_top + level_bottom - camera_h) / 2;
    return maximum(level_top, minimum(level_bottom - camera_h, page_y + (VIEW_H - camera_h) / 2));
}

static int is_seen(int i) { return meets(&boxes[i], target.left, target.top, target.width, target.height); }

static void draw_still_objects(void)
{
    fill(0, 0, target.width, target.height, SKY);
    for (int i = 0; i < object_count; i++) if (is_seen(i)) draw_still(&objects[i]);
    for (int i = 0; i < object_count; i++) {
        const object_t *o = &objects[i];
        if (is_fan(o) && meets(&boxes[i], target.left - FAN_END, target.top - FAN_END, target.width + 2 * FAN_END, target.height + 2 * FAN_END)) {
            draw_fan(o, o->x - target.left, o->y - target.top);
        }
    }
}

/* 0x84cc. A page to the side of the last one shares most of its picture, so only the rest is drawn. */
static void draw_scene(void)
{
    const int width = PAGE_W + 2 * margin_x, kept = width - VIEW_W, moved = page_x - scene.page_x;
    if (scene.drawn && !moved && scene.page_y == page_y) return;
    int from = 0, drawn_w = width;
    if (scene.drawn && scene.page_y == page_y && (moved == VIEW_W || moved == -VIEW_W)) {
        for (unsigned char *row = scene_pixels, *end = row + camera_h * width; row < end; row += width) {
            if (moved > 0) memmove(row, row + VIEW_W, (unsigned)kept);
            else memmove(row + VIEW_W, row, (unsigned)kept);
        }
        from = moved > 0 ? kept : 0;
        drawn_w = VIEW_W;
    }
    scene.drawn = 1;
    scene.page_x = page_x;
    scene.page_y = page_y;
    scene.top = target.top = camera_top();
    target.left = page_x - margin_x + from;
    draw_to(scene_pixels + from, width, drawn_w, camera_h);
    draw_still_objects();

    target.left = page_x - margin_x;
    target.width = width;
    scene.live_count = scene.over_count = 0;
    for (int moving = 0; moving < 2; moving++) {
        for (int i = 0; i < object_count; i++) {
            const object_t *o = &objects[i];
            if (moves(o) != moving || !is_seen(i)) continue;
            if (is_live(o)) scene.live[scene.live_count++] = (short)i;
            if (o->type == WATER || is_ring(o)) scene.over[scene.over_count++] = (short)i;
        }
    }
}

/* The rules move only what is on the page. Beyond it, what moves is where it will be once its page opens. */
static const object_t *where_it_is(const object_t *o)
{
    static object_t moved;
    if (!moves(o) || meets(&(box_t){(short)page_x, (short)page_y, (short)(page_x + PAGE_W), (short)(page_y + VIEW_H)}, o->x, o->y, o->w, o->h)) return o;
    moved = *o;
    move_object(&moved);
    return &moved;
}

static void copy_view(void)
{
    const unsigned char *from = scene_pixels + view_x;
    for (int y = 0; y < camera_h; y++, from += PAGE_W + 2 * margin_x) memcpy(pixel_at(0, y), from, (unsigned)camera_w);
}

static void draw_over_view(void)
{
    for (int i = 0; i < scene.live_count; i++) if (is_seen(scene.live[i])) draw_live(where_it_is(&objects[scene.live[i]]));
    draw(&pictures[(dying ? PIC_BURST_16 : PIC_BALL_16) + ball_size - SMALL], pixel_x - target.left, pixel_y - target.top);
    for (int i = 0; i < scene.over_count; i++) {
        if (meets(&boxes[scene.over[i]], pixel_x, pixel_y, ball_size, ball_size)) draw_over_ball(&objects[scene.over[i]]);
    }
}

/* 0x8448 */
static void draw_camera(unsigned char *pixels, int stride)
{
    MEASURE(PERF_SCENE, draw_scene());
    draw_to(pixels, stride, camera_w, camera_h);
    target.left = page_x + view_x - margin_x;
    target.top = scene.top;
    MEASURE(PERF_COPY, copy_view());
    MEASURE(PERF_LIVE, draw_over_view());
}

/* ---- What is kept ---- */

enum { SAVED_VERSION = 1, SCORES = 10, SCORE_LEVELS = 32, FIRST_LIVES = 3, SAVED_MOST = 256 };

/* How far a quick swipe rolls the ball: for so many ticks, and so many tenths of a block, which check.c compares with the game. */
enum { SWIPES = 5, SWIPE_MIDDLE = SWIPES / 2 };
static const struct { unsigned char ticks, tenths; } swipes[SWIPES] = {{14, 8}, {18, 12}, {21, 17}, {25, 24}, {29, 32}};

/* `game` is the unfinished level, or only its lives and score at the start of one. */
typedef struct {
    int32_t version, scores[SCORES];                /* each its points * SCORE_LEVELS + the level, the best first */
    int8_t quiet, narrow, reached;                  /* the sounds are off; the camera shows the original's view; the furthest level, for older versions */
    int8_t playing, level, unfinished;              /* there is a game to continue, in this level; it is in the middle of it */
    int8_t swipe, unused;                           /* the Swipe Distance, from the one in the middle */
    game_t game;
} saved_t;
_Static_assert(sizeof(saved_t) <= SAVED_MOST, "state_local_save() takes no more");
static saved_t saved = {.version = SAVED_VERSION}, in_flash;
static int load_op, save_op;                        /* load_op: until it is read, nothing is played or saved */
static int load_failed;                             /* what is there may be good, so nothing is written over it */

static void save(void) { if (!load_op && !load_failed) charm_save(&save_op, &in_flash, &saved, sizeof saved); }

static int is_valid(const saved_t *s, int size)
{
    if (size != sizeof *s || s->version != SAVED_VERSION) return 0;
    for (int i = 0; i < SCORES; i++) {
        int entry = s->scores[i];
        if (entry < 0 || entry / SCORE_LEVELS >= MAX_SCORE || entry % SCORE_LEVELS >= LEVELS || (i && entry > s->scores[i - 1])) return 0;
    }
    return within(s->swipe, -SWIPE_MIDDLE, SWIPE_MIDDLE) && within(s->reached, 0, LEVELS - 1) && within(s->level, 0, s->reached) && within(s->game.lives, 0, MAX_LIVES) &&
           within(s->game.score, 0, MAX_SCORE - 1) && (!s->unfinished || is_game(&s->game));
}

/* 0x9ec0 */
static void add_high_score(int points, int in_level)
{
    int entry = points * SCORE_LEVELS + in_level;
    if (!points) return;
    for (int i = 0; i < SCORES; i++) {
        if (entry <= saved.scores[i]) continue;
        int next = saved.scores[i];
        saved.scores[i] = entry;
        entry = next;
    }
}

/* ---- Sound ---- */

static int sound_op, sound_playing;

/* 0x12184: a sound stops only for one that matters as much. */
static void play_sound(void)
{
    if (sound != NO_SOUND && !saved.quiet && (!sound_op || sound_priority(sound) >= sound_priority(sound_playing))) {
        sound_playing = sound;
        sound_op = maximum(sound_play(sounds[sound].data, sounds[sound].size), 0);
    }
    sound = NO_SOUND;
}

/* ---- Menus ----
 *
 * They have the look of the game: its letters on the blue of its title, or on the level that waits, darker. A draw_...() of each screen
 * draws it and says what can be tapped, so what is drawn and what is tapped can't differ. */

static enum { TITLE, LEVEL_LIST, SCORE_LIST, OPTIONS, SWIPE, HELP, QUESTION, MESSAGE, PAUSED, CHEATS, PLAYING } screen;
static int level, in_game;                          /* in_game: a level is behind the screen, or plays */
static int cheats_known;                            /* until the app closes */

/* What an item does. */
enum { GO_BACK, CONTINUE, RESUME, END_GAME, ASK_END_GAME, OPEN_TITLE, OPEN_LEVELS, OPEN_SCORES, OPEN_OPTIONS, OPEN_HELP,
       OPEN_CHEATS, OPEN_SWIPE, SWIPE_LESS, SWIPE_MORE, SWITCH_SOUND, SWITCH_VIEW, FIRST_CHEAT = 100, FIRST_LEVEL = 200 };
enum { CHEAT_UNHURT, CHEAT_BIGGER, CHEAT_SMALLER, CHEAT_INVERSE, CHEAT_SPEED, CHEAT_JUMP, CHEAT_END, CHEAT_COUNT };

enum { MOST_ITEMS = LEVELS, NO_ITEM = -1 };
static struct { box_t box; int does; } items[MOST_ITEMS];
static int item_count, selected, pressed;           /* selected: what the right button does; pressed: what the finger is on */
static int menu_plot;                               /* 0 while a level plays */

/* Shows pixels at twice their size. Everything here is in the original's pixels, which are the charm's dp. */
static int doubled_plot(int width, int height, int y)
{
    int plot = ui_create(W_PLOT, UI_ROOT);
    ui_set(plot, P_WIDTH, charm_px(width));
    ui_set(plot, P_HEIGHT, charm_px(height));
    ui_align(plot, ALIGN_CENTER, 0, charm_px(y));
    return plot;
}

static void show_pixels(int plot, int width, int height, const unsigned short *with_colors)
{
    ui_plot_levels(plot, width, frame_pixels, width * height, with_colors, sizeof colors);
}

static int add_item(int x, int y, int w, int h, int does)
{
    items[item_count].box = (box_t){(short)x, (short)y, (short)(x + w), (short)(y + h)};
    items[item_count].does = does;
    return item_count++ == selected;
}

/* The lists' grid: four rows of panels, clear of the screen's round corners. The dialogs use the last two. */
enum { MARGIN = 14, GAP = 4, PANEL_W = SCREEN_W - 2 * MARGIN, HALF_W = (PANEL_W - GAP) / 2, PANEL_H = 38, ROW_STEP = PANEL_H + GAP };
enum { HEADING_Y = 34, LIST_Y = 62, LAST_ROWS_Y = LIST_Y + 2 * ROW_STEP, LETTER_H = 12 };
static int next_y;                                  /* where the next row or line goes */

static void add_heading(const char *text)
{
    draw_text(&large_font, SCREEN_W / 2, HEADING_Y, TEXT_MIDDLE, text, MENU_WHITE);
    next_y = LIST_Y;
}

static void fill_rounded(int x, int y, int w, int h, int radius, int color)
{
    for (int i = 0; i < h; i++) {
        double from_middle = radius - 0.5 - minimum(i, h - 1 - i);
        int inset = from_middle > 0.0 ? (int)(radius - sqrt(radius * radius - from_middle * from_middle) + 0.5) : 0;
        fill_run(x + inset, y + i, w - 2 * inset, color);
    }
}

/* A pill, or a circle if it is as wide as high. A finger can also hit half of the gap around it. Returns the color for what is in it. */
static int add_pill(int x, int y, int w, int h, int does)
{
    int is_selected = add_item(x - GAP / 2, y - GAP / 2, w + GAP, h + GAP, does);
    fill_rounded(x, y, w, h, h / 2, is_selected ? MENU_LIT : MENU_PANEL);
    return is_selected ? MENU_EDGE : MENU_WHITE;
}

/* `value`, if there is one, is at the right end, and then the text at the left. */
static void add_panel(int x, int y, int w, int h, const char *text, const char *value, int does)
{
    enum { INSET = 18 };
    int color = add_pill(x, y, w, h, does), baseline = y + (h + LETTER_H) / 2;
    if (!value) {
        draw_text(&medium_font, x + w / 2, baseline, TEXT_MIDDLE, text, color);
        return;
    }
    draw_text(&medium_font, x + INSET, baseline, TEXT_LEFT, text, color);
    draw_text(&medium_font, x + w - INSET, baseline, TEXT_RIGHT, value, color);
}

static void add_row(const char *text, const char *value, int does)
{
    add_panel(MARGIN, next_y, PANEL_W, PANEL_H, text, value, does);
    next_y += ROW_STEP;
}

static void add_pair(const char *left, int left_does, const char *right, int right_does)
{
    add_panel(MARGIN, next_y, HALF_W, PANEL_H, left, 0, left_does);
    add_panel(MARGIN + HALF_W + GAP, next_y, HALF_W, PANEL_H, right, 0, right_does);
    next_y += ROW_STEP;
}

static void add_line(const font_t *font, const char *text)
{
    enum { LINE_STEP = 20 };
    draw_text(font, SCREEN_W / 2, next_y, TEXT_MIDDLE, text, MENU_WHITE);
    next_y += LINE_STEP;
}

static char *add_level(char *to, int i) { return charm_add_number(charm_add_text(to, "Level "), i + 1); }

/* The game goes on with one large button. The rest are icons below it. */
static void draw_title(void)
{
    enum { PLAY_W = 132, PLAY_H = 36, PLAY_Y = 152, ICONS_Y = 194, CIRCLE = 36, ICON_STEP = 48 };
    static const struct { const unsigned char *icon; int does; } icons[] = {
        {icon_levels, OPEN_LEVELS}, {icon_scores, OPEN_SCORES}, {icon_options, OPEN_OPTIONS}};
    const picture_t *logo = &pictures[PIC_LOGO];
    draw(logo, (SCREEN_W - logo->w) / 2, 0);
    if (load_op) return;                            /* nothing can be played before what is kept is read */
    add_panel((SCREEN_W - PLAY_W) / 2, PLAY_Y, PLAY_W, PLAY_H, saved.playing ? "Continue" : "Play", 0, CONTINUE);
    enum { ICONS = sizeof icons / sizeof *icons };
    for (int i = 0; i < ICONS; i++) {
        int x = (SCREEN_W - CIRCLE - (ICONS - 1) * ICON_STEP) / 2 + i * ICON_STEP;
        int color = add_pill(x, ICONS_Y, CIRCLE, CIRCLE, icons[i].does);
        draw_glyph(icons[i].icon, x + (CIRCLE - ICON) / 2, ICONS_Y + (CIRCLE - ICON) / 2, ICON, color);
    }
}

static void draw_levels(void)
{
    enum { COLUMNS = 5, W = 32, H = 32, X_STEP = 42, Y_STEP = H + GAP, LEFT = (SCREEN_W - (COLUMNS - 1) * X_STEP - W) / 2, TOP = 48 };
    enum { LAST_ROW = LEVELS / COLUMNS * COLUMNS, LAST_LEFT = (SCREEN_W - (LEVELS % COLUMNS - 1) * X_STEP - W) / 2 };
    add_heading("Levels");
    for (int i = 0; i < LEVELS; i++) {
        char text[4];
        int x = (i < LAST_ROW ? LEFT : LAST_LEFT) + i % COLUMNS * X_STEP, y = TOP + i / COLUMNS * Y_STEP;
        charm_add_number(text, i + 1);
        add_panel(x, y, W, H, text, 0, FIRST_LEVEL + i);
    }
}

static void draw_scores(void)
{
    enum { PLACE_X = 45, POINTS_X = 128, LEVEL_X = 150, FIRST_Y = 58, LINE_STEP = 18 };
    add_heading("High Scores");
    next_y = FIRST_Y;
    if (!saved.scores[0]) {
        next_y = SCREEN_H / 2;
        add_line(&medium_font, "Finish a game to see");
        add_line(&medium_font, "its points here.");
    }
    for (int i = 0; i < SCORES && saved.scores[i]; i++) {
        char place[4], points[12], in_level[16];
        charm_add_number(place, i + 1);
        charm_add_number(points, saved.scores[i] / SCORE_LEVELS);
        add_level(in_level, saved.scores[i] % SCORE_LEVELS);
        draw_text(&small_font, PLACE_X, next_y, TEXT_RIGHT, place, MENU_WHITE);
        draw_text(&small_font, POINTS_X, next_y, TEXT_RIGHT, points, MENU_WHITE);
        draw_text(&small_font, LEVEL_X, next_y, TEXT_LEFT, in_level, MENU_WHITE);
        next_y += LINE_STEP;
    }
}

static const char *on_or_off(int on) { return on ? "On" : "Off"; }

static void draw_options(void)
{
    add_heading("Options");
    add_row("Sound", on_or_off(!saved.quiet), SWITCH_SOUND);
    add_row("Wide View", on_or_off(!saved.narrow), SWITCH_VIEW);
    char step[4];                                   /* there is no room for "3 of 5" */
    charm_add_number(step, saved.swipe + SWIPE_MIDDLE + 1);
    add_row("Swipe Distance", step, OPEN_SWIPE);
    add_row("Help", "", OPEN_HELP);
}

/* The ball rolls as far as a quick swipe takes it, each time that changes. */
static int swipe_ms;                                /* since it started; it is there after SWIPE_MS */
enum { SWIPE_MS = 600 };

static void draw_swipe(void)
{
    enum { BOX_Y = LIST_Y - 2, BOX_H = 76, FLOOR = BOX_Y + 44, START = MARGIN + 28 };
    enum { SLIDER_Y = BOX_Y + BOX_H + 30, INSET = PANEL_H + 4, STEP_W = (PANEL_W - 2 * INSET) / SWIPES, STEP_H = 8, SIGN = 12 };
    const picture_t *ball = &pictures[PIC_BALL_16], *brick = &pictures[PIC_BRICK];
    int step = saved.swipe + SWIPE_MIDDLE, tenths = swipes[step].tenths;
    double left = 1.0 - (double)swipe_ms / SWIPE_MS;
    add_heading("Swipe Distance");
    fill_rounded(MARGIN, BOX_Y, PANEL_W, BOX_H, PANEL_H / 2, MENU_PANEL);
    draw_pattern(brick, START - 8, FLOOR, PANEL_W - 2 * (START - 8 - MARGIN), brick->h, START - 8, FLOOR);
    draw(ball, START + (int)(tenths * BLOCK / 10.0 * (1.0 - left * left)), FLOOR - ball->h);
    char text[16], *end = charm_add_number(text, tenths / 10);
    *end++ = '.';
    charm_add_text(charm_add_number(end, tenths % 10), " blocks");
    draw_text(&medium_font, SCREEN_W / 2, BOX_Y + BOX_H + 20, TEXT_MIDDLE, text, MENU_WHITE);

    fill_rounded(MARGIN, SLIDER_Y, PANEL_W, PANEL_H, PANEL_H / 2, MENU_PANEL);
    for (int i = 0; i < SWIPES; i++)
        fill_rounded(MARGIN + INSET + i * STEP_W + 1, SLIDER_Y + (PANEL_H - STEP_H) / 2, STEP_W - 2, STEP_H, STEP_H / 2, i <= step ? MENU_WHITE : MENU_EDGE);
    for (int more = 0; more < 2; more++) {
        int x = more ? MARGIN + PANEL_W - PANEL_H : MARGIN, middle = SLIDER_Y + PANEL_H / 2;
        int color = add_pill(x, SLIDER_Y, PANEL_H, PANEL_H, more ? SWIPE_MORE : SWIPE_LESS);
        fill(x + (PANEL_H - SIGN) / 2, middle - 1, SIGN, 2, color);
        if (more) fill(x + PANEL_H / 2 - 1, middle - SIGN / 2, 2, SIGN, color);
    }
}

enum { ARROW_LEFT, ARROW_UP, ARROW_RIGHT, ARROW_DOWN };

/* (x, y) is its tip, and its shaft as long as its head. */
static void draw_arrow(int x, int y, int way, int head)
{
    const int half = head / 3, back = way == ARROW_LEFT || way == ARROW_UP ? 1 : -1;
    for (int i = 0; i < 2 * head; i++) {
        int wide = i < head ? i : half;
        if (way == ARROW_LEFT || way == ARROW_RIGHT) fill(x + back * i, y - wide, 1, 2 * wide + 1, MENU_WHITE);
        else fill(x - wide, y + back * i, 2 * wide + 1, 1, MENU_WHITE);
    }
}

/* The charm from the front: its three buttons on the top edge, and a thumb on its screen with the ways it can go. */
static void draw_help(void)
{
    enum { BODY_X = 30, BODY_Y = 78, BODY_W = 180, BODY_H = 102, BODY_R = 22, FRAME = 5 };
    enum { BUTTON_W = 22, BUTTON_H = 8, BUTTON_STEP = 48 };
    enum { THUMB = 26, THUMB_Y = BODY_Y + 64, HEAD = 9, FROM_THUMB = THUMB / 2 + 6 + 2 * HEAD };
    static const char *const buttons[] = {"Menu", 0, "Jump"};
    add_heading("Help");
    for (int i = 0; i < 3; i++) {
        int x = SCREEN_W / 2 + (i - 1) * BUTTON_STEP;
        fill_rounded(x - BUTTON_W / 2, BODY_Y - BUTTON_H / 2 - 1, BUTTON_W, BUTTON_H, 3, buttons[i] ? MENU_WHITE : MENU_GRAY);
        if (!buttons[i]) continue;
        draw_text(&small_font, x, BODY_Y - 22, TEXT_MIDDLE, buttons[i], MENU_WHITE);
        draw_arrow(x, BODY_Y - 7, ARROW_DOWN, 5);
    }
    fill_rounded(BODY_X, BODY_Y, BODY_W, BODY_H, BODY_R, MENU_EDGE);
    fill_rounded(BODY_X + FRAME, BODY_Y + FRAME, BODY_W - 2 * FRAME, BODY_H - 2 * FRAME, BODY_R - FRAME, MENU_PANEL);
    fill_rounded((SCREEN_W - THUMB) / 2, THUMB_Y - THUMB / 2, THUMB, THUMB, THUMB / 2, MENU_WHITE);
    draw_arrow(SCREEN_W / 2 - FROM_THUMB, THUMB_Y, ARROW_LEFT, HEAD);
    draw_arrow(SCREEN_W / 2, THUMB_Y - FROM_THUMB, ARROW_UP, HEAD);
    draw_arrow(SCREEN_W / 2 + FROM_THUMB, THUMB_Y, ARROW_RIGHT, HEAD);
    for (int side = -1; side <= 1; side += 2) draw_text(&small_font, SCREEN_W / 2 + side * FROM_THUMB, THUMB_Y + 26, TEXT_MIDDLE, "roll", MENU_WHITE);
    draw_text(&small_font, SCREEN_W / 2 + 2 * HEAD, THUMB_Y - FROM_THUMB + 15, TEXT_LEFT, "jump", MENU_WHITE);
    next_y = BODY_Y + BODY_H + 22;
    add_line(&small_font, "A tap jumps too.");
    add_line(&small_font, "All rings open the exit.");
}

static void draw_pause(void)
{
    char text[16];
    add_level(text, level);
    add_heading(text);
    add_row("Resume", 0, RESUME);
    if (cheats_known || unhurt) add_pair("Options", OPEN_OPTIONS, "Cheats", OPEN_CHEATS);
    else add_row("Options", 0, OPEN_OPTIONS);
    add_row("Main Menu", 0, OPEN_TITLE);
    add_row("End Game", 0, ASK_END_GAME);
}

/* The hidden key codes of the original (resource 23, 0x9748). */
static void draw_cheats(void)
{
    add_heading("Cheats");
    add_row("Unhurt", on_or_off(unhurt), FIRST_CHEAT + CHEAT_UNHURT);
    add_pair("Bigger", FIRST_CHEAT + CHEAT_BIGGER, "Smaller", FIRST_CHEAT + CHEAT_SMALLER);
    add_pair("Fall Up", FIRST_CHEAT + CHEAT_INVERSE, "Jump", FIRST_CHEAT + CHEAT_JUMP);
    add_pair("Speed", FIRST_CHEAT + CHEAT_SPEED, "Finish", FIRST_CHEAT + CHEAT_END);
}

/* A question can be canceled. After a message there is only what comes next, or the main menu. */
enum { CANCEL = 1 };                                /* its place among the items of a question */
static struct {
    char heading[24], detail[2][32];
    const char *action;
    int does;
} dialog;

static void draw_dialog(void)
{
    enum { DETAIL_Y = 88 };
    add_heading(dialog.heading);
    next_y = DETAIL_Y;
    for (int i = 0; i < 2; i++) add_line(&medium_font, dialog.detail[i]);
    next_y = LAST_ROWS_Y;
    add_row(dialog.action, 0, dialog.does);
    if (screen == QUESTION) add_row("Cancel", 0, GO_BACK);
    else add_row("Main Menu", 0, OPEN_TITLE);
}

static void draw_behind_menu(void)
{
    draw_to(frame_pixels, SCREEN_W, SCREEN_W, SCREEN_H);
    if (!in_game) {
        fill(0, 0, SCREEN_W, SCREEN_H, MENU_BLUE);
        return;
    }
    draw_pattern(&pictures[PIC_BAR], 0, 0, SCREEN_W, BAR_H, 0, 0);
    if (camera_w != WIDE_W) set_camera(WIDE_W, WIDE_H);
    draw_camera(frame_pixels + BAR_H * SCREEN_W, SCREEN_W);
    draw_to(frame_pixels, SCREEN_W, SCREEN_W, SCREEN_H);
}

static void draw_menu(void)
{
    static void (*const draw_screen[PLAYING])(void) = {
        [TITLE] = draw_title, [LEVEL_LIST] = draw_levels, [SCORE_LIST] = draw_scores, [OPTIONS] = draw_options, [SWIPE] = draw_swipe, [HELP] = draw_help,
        [QUESTION] = draw_dialog, [MESSAGE] = draw_dialog, [PAUSED] = draw_pause, [CHEATS] = draw_cheats};
    item_count = 0;
    draw_behind_menu();
    draw_screen[screen]();
    show_pixels(menu_plot, SCREEN_W, SCREEN_H, in_game ? dimmed_colors : colors);
}

static void open_menu(int which)
{
    screen = which;
    selected = which == LEVEL_LIST ? saved.level : which == SWIPE ? 1 : which == QUESTION ? CANCEL : 0;   /* two quick presses lose no game */
    pressed = NO_ITEM;
    if (which == TITLE || which == SCORE_LIST) in_game = 0;
    swipe_ms = SWIPE_MS;
    sys_frame_rate(0);
    if (!menu_plot) {
        sys_game_controls(0);
        ui_clean(UI_ROOT);
        menu_plot = doubled_plot(SCREEN_W, SCREEN_H, 0);
    }
    draw_menu();
}

static void open_dialog(int which, const char *action, int does)
{
    dialog.action = action;
    dialog.does = does;
    open_menu(which);
}

static void ask_new_game(int at_level)
{
    charm_add_text(add_level(charm_add_text(dialog.heading, "Start "), at_level), "?");
    charm_add_text(dialog.detail[0], "This ends the game");
    charm_add_text(dialog.detail[1], "you play now.");
    open_dialog(QUESTION, "Start", FIRST_LEVEL + at_level);
}

static void ask_end_game(void)
{
    charm_add_text(dialog.heading, "End Game?");
    charm_add_text(dialog.detail[0], "Your score will count.");
    dialog.detail[1][0] = 0;
    open_dialog(QUESTION, "End Game", END_GAME);
}

/* The points under what happened. */
static void show_result(const char *what, const char *action, int does)
{
    charm_add_text(dialog.detail[0], what);
    charm_add_text(charm_add_number(dialog.detail[1], score), " points");
    open_dialog(MESSAGE, action, does);
}

/* ---- The controls while a level plays ----
 * A finger may land anywhere. It rolls the ball by sliding, and makes it jump by swiping up or with a tap. */

typedef struct {
    int x, y;
} spot_t;
enum { SLIDE = 8, RISE = 20 };                      /* dp until a slide rolls the ball, and until a swipe up makes it jump */
enum { TAP_MS = 250, RISE_MS = 300 };               /* the longest tap, and the longest from 8 dp up to 20: a thumb that creeps is slower */
static struct {
    enum { AWAY, RESTS, MOVED, STEERS } finger;     /* since it landed. One that landed before the level went on is AWAY */
    spot_t slide, rise;                             /* where its next slide and its next rise count from */
    uint32_t landed_ms, rise_ms;                    /* rise_ms: when it began to rise */
    int jumped;                                     /* by this rise: the next one needs the finger to come down first */
    int roll, push;                                 /* the key that rolls the ball, and for how many ticks even without the finger */
    int button;
} controls;

/* Whether a finger that went this far across went steeply enough along to mean it: a swipe up at an angle means both ways. */
static int means(int along, int across) { return 2 * along > across; }

/* Each spot follows a finger that goes the other way, so what it did before never counts. */
static void follow_finger(spot_t at)
{
    const int step = charm_px(SLIDE);
    int sideways = __builtin_abs(at.x - controls.slide.x), upright = __builtin_abs(at.y - controls.slide.y);
    int way = at.x < controls.slide.x ? KEY_LEFT : KEY_RIGHT, slides = sideways >= step && means(sideways, upright);
    if (slides) {
        if (way != controls.roll || controls.finger != STEERS) controls.push = swipes[saved.swipe + SWIPE_MIDDLE].ticks;   /* at least so long */
        controls.roll = way;
        controls.finger = STEERS;
    } else if (controls.finger == RESTS && upright >= step) controls.finger = MOVED;
    int goes_on = controls.finger == STEERS && way == controls.roll;   /* so a slide back counts from the farthest it went */
    if (goes_on || (upright >= step && !means(sideways, upright))) controls.slide = at;

    int up = controls.rise.y - at.y, beside = __builtin_abs(at.x - controls.rise.x);
    uint32_t now = (uint32_t)sys_millis();
    if (up < step) controls.rise_ms = now;          /* it hasn't left its place */
    if (!controls.jumped && up >= charm_px(RISE) && means(up, beside)) {
        keys_tapped |= KEY_JUMP;
        controls.jumped = 1;
    } else if (up <= -step) controls.jumped = 0;
    if (controls.jumped ? up > 0 : up < 0 || now - controls.rise_ms > RISE_MS || (beside >= step && !means(up, beside))) {
        controls.rise = at;
        controls.rise_ms = now;
    }
}

static void read_controls(int type, int a, int b)
{
    spot_t at = {a, b};
    if (type == EV_BUTTON && a == BUTTON_PRIMARY && b != BTN_LONG) {
        controls.button = b == BTN_DOWN ? KEY_JUMP : 0;
        keys_tapped |= controls.button;
    } else if (type == EV_TOUCH_DOWN) {
        controls.finger = RESTS;
        controls.slide = controls.rise = at;
        controls.landed_ms = controls.rise_ms = (uint32_t)sys_millis();
        controls.jumped = 0;
    } else if ((type == EV_TOUCH_MOVE || type == EV_TOUCH_UP) && controls.finger != AWAY) {
        follow_finger(at);
        if (type == EV_TOUCH_MOVE) return;
        if (controls.finger == RESTS && (uint32_t)sys_millis() - controls.landed_ms < TAP_MS) keys_tapped |= KEY_JUMP;
        controls.finger = AWAY;
    }
}

/* The keys for the next tick. */
static int keys_now(void)
{
    if (controls.push) controls.push--;
    else if (controls.finger != STEERS) controls.roll = 0;
    return controls.roll | controls.button;
}

/* ---- Hints ----
 * How to play, over level 1 when it starts, each until the player does what it says. The next person may be new to it, so they come again. */

static const struct {
    const char *lines[2];
    int keys;
} hints[] = {{{"Slide to roll"}, KEY_LEFT | KEY_RIGHT}, {{"Swipe up to jump", "or right button"}, KEY_JUMP}};
enum { HINTS = sizeof hints / sizeof *hints };
static int hint = HINTS;                            /* the one that shows, or none */

static void follow_hints(void)
{
    while (hint < HINTS && (controls.roll | controls.button | keys_tapped) & hints[hint].keys) hint++;
}

static void draw_hint(void)
{
    enum { FIRST_Y = 22, LINE_STEP = 18 };
    if (hint == HINTS) return;
    draw_to(frame_pixels, camera_w, camera_w, camera_h);
    for (int i = 0; i < 2 && hints[hint].lines[i]; i++)
        draw_text(&small_font, camera_w / 2, FIRST_Y + i * LINE_STEP, TEXT_MIDDLE, hints[hint].lines[i], MENU_WHITE);
}

/* ---- Playing ---- */

/* What the bar shows. */
typedef struct {
    int lives, rings, score, gauge, flash;
} bar_t;
static bar_t bar_shown;
static int camera_plot, bar_plot, bar_top;          /* bar_top: from the screen's middle, in dp */

/* The bar has the level above, and below it the lives and the rings left, each after its icon, and at the right end the score. */
enum { LINE_H = BAR_H / 2, LINE_2 = LINE_H + LINE_H / 2, BASELINE_1 = 15, BASELINE_2 = 35 };
enum { COUNTER_W = VIEW_W / 4, EDGE = 8, ICON_GAP = 4 };
enum { GAUGE_FULL = 10 };

/* 0xc0e4: how much is left, in the bar's colors turned around. */
static void draw_counter(int counter, const picture_t *icon, int count, int left)
{
    int x = counter * COUNTER_W, h = LINE_H * left / GAUGE_FULL;
    char text[12];
    charm_add_number(text, count);
    draw_pattern(&pictures[PIC_BAR_INVERTED], x, BAR_H - h, COUNTER_W, h, 0, 0);
    draw(icon, x + EDGE, LINE_2 - icon->h / 2);
    draw_text(&small_font, x + EDGE + icon->w + ICON_GAP, BASELINE_2, TEXT_LEFT, text, MENU_WHITE);
}

static void draw_bar(void)
{
    enum { FLASH_TICKS = TICK_HZ / 5, FLASHES = 3 };
    static int last_life_since;                     /* clock, from when the bar flashes for the last life (0xc56c) */
    if (lives || clock < last_life_since) last_life_since = clock;
    int flash = (clock - last_life_since) / FLASH_TICKS;
    bar_t now = {maximum(lives, 0), rings_left, score, (power_left * GAUGE_FULL + POWER_TICKS - 1) / POWER_TICKS,
                 !lives && flash < 2 * FLASHES && flash % 2 == 0};
    if (!memcmp(&now, &bar_shown, sizeof now)) return;
    bar_shown = now;
    draw_to(frame_pixels, camera_w, camera_w, BAR_H);
    draw_pattern(&pictures[PIC_BAR], 0, 0, camera_w, BAR_H, 0, 0);
    draw_counter(0, &pictures[PIC_LIFE_ICON], now.lives, now.flash ? GAUGE_FULL : 0);
    draw_counter(1, &pictures[PIC_RING_ICON], now.rings, now.gauge);
    char text[16];
    add_level(text, level);
    draw_text(&small_font, camera_w / 2, BASELINE_1, TEXT_MIDDLE, text, MENU_WHITE);
    charm_add_number(text, now.score);
    draw_text(&small_font, camera_w - EDGE, BASELINE_2, TEXT_RIGHT, text, MENU_WHITE);
    show_pixels(bar_plot, camera_w, BAR_H, colors);
}

static void draw_game(void)
{
    draw_bar();
    draw_camera(frame_pixels, camera_w);
    draw_hint();
    MEASURE(PERF_SHOW, show_pixels(camera_plot, camera_w, camera_h, colors));
}

enum { MOST_FPS = 30 };                             /* the charm's most; the original drew 21 times a second */
static int32_t last_ms;
static int ms_left;                                 /* time not played yet, in ms * TICK_HZ */

static void show_game(void)
{
    screen = PLAYING;
    in_game = 1;
    menu_plot = 0;
    ui_clean(UI_ROOT);
    if (saved.narrow) set_camera(VIEW_W, VIEW_H);
    else set_camera(WIDE_W, WIDE_H);
    bar_top = -(BAR_H + camera_h) / 2;
    bar_plot = doubled_plot(camera_w, BAR_H, bar_top + BAR_H / 2);
    camera_plot = doubled_plot(camera_w, camera_h, bar_top + BAR_H + camera_h / 2);
    bar_shown.lives = -1;
    keys_tapped = ms_left = 0;
    memset(&controls, 0, sizeof controls);
    last_ms = sys_millis();
    draw_game();
    sys_frame_rate(MOST_FPS);
    sys_game_controls(1);
}

/* What Continue comes back to from here: the start of a level. */
static void keep_start(int at_level, int with_score, int with_lives)
{
    saved.playing = 1;
    saved.unfinished = 0;
    saved.level = (int8_t)at_level;
    saved.reached = (int8_t)maximum(saved.reached, at_level);
    saved.game = (game_t){.score = with_score, .lives = (int8_t)with_lives, .ball_size = SMALL};
}

static void continue_game(void)
{
    if (!saved.playing) keep_start(0, 0, FIRST_LIVES);
    level = saved.level;
    load_level(levels[level]);
    lives = saved.game.lives;
    score = saved.game.score;
    if (saved.unfinished) restore_game(&saved.game);
    hint = level || saved.unfinished ? HINTS : 0;
    show_game();
}

/* 3 lives and no points (0xb84c, 0xb874) */
static void new_game(int at_level)
{
    if (saved.playing) add_high_score(saved.game.score, saved.level);
    keep_start(at_level, 0, FIRST_LIVES);
    save();
    continue_game();
}

static void keep_game(void)
{
    saved.unfinished = 1;
    saved.game = store_game();
    save();
}

static void pause_game(void)
{
    keep_game();
    open_menu(PAUSED);
}

static void cheat(int which)
{
    static const unsigned char events[CHEAT_COUNT] = {[CHEAT_BIGGER] = BIGGER, [CHEAT_SMALLER] = SMALLER, [CHEAT_INVERSE] = INVERSE,
                                                      [CHEAT_SPEED] = HACCEL, [CHEAT_JUMP] = VACCEL};
    if (which == CHEAT_UNHURT) unhurt = !unhurt;
    if (which == CHEAT_END) level_done = 1;
    if (events[which] && !dying) {
        event = events[which];
        handle_event();
    }
    show_game();
}

/* 0xe330, and after the last level 0xda94 */
static void end_level(void)
{
    int last = level == LEVELS - 1;
    if (last) {
        add_high_score(score, level);
        saved.playing = 0;
    } else keep_start(level + 1, score, lives);
    save();
    play(SOUND_END);
    add_level(dialog.heading, level);
    show_result(last ? "All levels complete!" : "Completed!", last ? "High Scores" : "Next Level", last ? OPEN_SCORES : CONTINUE);
}

/* The points count, and the level can be played again without them. */
static void end_game(void)
{
    add_high_score(score, level);
    saved.playing = 0;
    save();
}

/* 0xe318 */
static void game_over(void)
{
    end_game();
    play(SOUND_END);
    charm_add_text(dialog.heading, "Game Over");
    show_result("No lives left.", "Play Again", FIRST_LEVEL + level);
}

/* ---- Input ---- */

static void go_back(void);

static void roll_preview(void)
{
    swipe_ms = 0;
    draw_menu();
    last_ms = sys_millis();
    sys_frame_rate(MOST_FPS);
}

static void act(int does)
{
    if (does >= FIRST_LEVEL) {
        if (screen == LEVEL_LIST && saved.playing) ask_new_game(does - FIRST_LEVEL);
        else new_game(does - FIRST_LEVEL);
        return;
    }
    if (does >= FIRST_CHEAT) { cheat(does - FIRST_CHEAT); return; }
    switch (does) {
    case GO_BACK: go_back(); break;
    case CONTINUE: continue_game(); break;
    case RESUME: show_game(); break;
    case END_GAME:
        end_game();
        open_menu(SCORE_LIST);
        break;
    case ASK_END_GAME: ask_end_game(); break;
    case OPEN_TITLE: open_menu(TITLE); break;
    case OPEN_LEVELS: open_menu(LEVEL_LIST); break;
    case OPEN_SCORES: open_menu(SCORE_LIST); break;
    case OPEN_OPTIONS: open_menu(OPTIONS); break;
    case OPEN_HELP: open_menu(HELP); break;
    case OPEN_CHEATS: open_menu(CHEATS); break;
    case OPEN_SWIPE:
        open_menu(SWIPE);
        roll_preview();
        break;
    case SWIPE_LESS:
    case SWIPE_MORE:
        saved.swipe = (int8_t)maximum(-SWIPE_MIDDLE, minimum(SWIPE_MIDDLE, saved.swipe + (does == SWIPE_MORE ? 1 : -1)));
        save();
        roll_preview();
        break;
    case SWITCH_SOUND:
        saved.quiet = !saved.quiet;
        if (saved.quiet) sound_stop();
        save();
        draw_menu();
        break;
    case SWITCH_VIEW:
        saved.narrow = !saved.narrow;
        save();
        draw_menu();
        break;
    default: break;
    }
}

static void go_back(void)
{
    if (screen == TITLE) sys_exit();
    else if (screen == PAUSED) show_game();
    else if (screen == HELP || screen == SWIPE) open_menu(OPTIONS);
    else if (in_game && screen != MESSAGE) open_menu(PAUSED);
    else if (screen == QUESTION) open_menu(LEVEL_LIST);
    else open_menu(TITLE);
}

/* An item is chosen when the finger lifts from it. One that slides off it, or swipes, chooses nothing. */
static void touch_menu(int type, int x, int y)
{
    int on = NO_ITEM;
    x = x * SCREEN_W / sys_info(INFO_SCREEN_WIDTH);
    y = y * SCREEN_H / sys_info(INFO_SCREEN_HEIGHT);
    for (int i = 0; i < item_count; i++) if (meets(&items[i].box, x, y, 1, 1)) on = i;
    if (type == EV_TOUCH_DOWN) pressed = on;
    else if (type == EV_GESTURE || on != pressed) pressed = NO_ITEM;
    if (type == EV_TOUCH_DOWN && on != NO_ITEM && on != selected) {
        selected = on;
        draw_menu();
    }
    if (type == EV_TOUCH_UP && pressed != NO_ITEM) act(items[pressed].does);
}

/* Five taps on the logo. */
static void count_taps(int type, int y)
{
    enum { TAPS = 5 };
    static int taps;
    if (type != EV_TOUCH_DOWN || y > charm_px(pictures[PIC_LOGO].h)) return;
    if (++taps == TAPS) {
        cheats_known = 1;
        play(SOUND_POWER);
        play_sound();
    }
}

/* ---- The app ---- */

static void take_saved(int size)
{
    load_op = 0;
    load_failed = size < 0 && size != ERR_NOT_FOUND;
    if (is_valid(&in_flash, size)) saved = in_flash;
    open_menu(TITLE);
    play(SOUND_START);
    play_sound();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    load_op = state_local_load(&in_flash, sizeof in_flash);
    if (load_op < 0) take_saved(load_op);
    else open_menu(TITLE);                          /* the sound waits to know whether it may */
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    static int pressed_on, touched_on;              /* a button or a finger down on one screen does nothing on the next */
    int up = charm_button_up(type, a, b);
    if (type == EV_BUTTON && b == BTN_DOWN) pressed_on = screen;
    if (pressed_on != (int)screen) up = 0;
    if (type == EV_TOUCH_DOWN) touched_on = screen;
    if ((type == EV_TOUCH_MOVE || type == EV_TOUCH_UP || type == EV_GESTURE) && touched_on != (int)screen) return;
    charm_saved(&save_op, type, a, b);
    if (type == EV_DONE && load_op && a == load_op) take_saved(b);
    if (type == EV_DONE && a == sound_op) sound_op = 0;
    if (screen == PLAYING) {
        /* A finger that rolls the ball swipes all the time, so a swipe doesn't go back. */
        int on_bar = type == EV_TOUCH_DOWN && b < sys_info(INFO_SCREEN_HEIGHT) / 2 + charm_px(bar_top + BAR_H);
        if (up == BUTTON_SECONDARY || on_bar || (type == EV_SCREEN && !a)) pause_game();
        else read_controls(type, a, b);
        return;
    }
    if (charm_back(type, a, up)) {
        go_back();
        return;
    }
    if (screen == TITLE) count_taps(type, b);
    if (type == EV_TOUCH_DOWN || type == EV_TOUCH_MOVE || type == EV_TOUCH_UP || type == EV_GESTURE) touch_menu(type, a, b);
    else if (up == BUTTON_PRIMARY && selected < item_count) act(items[selected].does);
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now)
{
    enum { SECOND_MS = 1000, MOST_MS = 200 };       /* after a hitch the game goes on, and doesn't catch up */
    if (screen != PLAYING && screen != SWIPE) return;
    int passed = (int)((uint32_t)now - (uint32_t)last_ms);
    if (passed < 0 || passed > MOST_MS) passed = MOST_MS;
    last_ms = now;
    if (screen == SWIPE) {
        swipe_ms = minimum(swipe_ms + passed, SWIPE_MS);
        draw_menu();
        if (swipe_ms == SWIPE_MS) sys_frame_rate(0);
        return;
    }
    ms_left += passed * TICK_HZ;
    follow_hints();
    MEASURE(PERF_TICKS, for (; ms_left >= SECOND_MS && lives >= 0 && !level_done; ms_left -= SECOND_MS) {
        keys_held = keys_now();
        tick();
    });
    if (level_done) end_level();
    else if (lives < 0) game_over();
    else draw_game();
    play_sound();
    log_perf(passed);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (screen == PLAYING) keep_game();
    else save();                                    /* once more if it failed */
}
