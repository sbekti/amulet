/* The character over the meters: Clawd for Claude and the Codex pet for Codex. Their art isn't ours to publish, so only
 * a private build has it (tools/amulet/clawd.py defines ART). Without it, a mascot of our own stands still. */
#pragma once

enum { FRAME = 2 };   /* its timer */
/* What a scene is for. The first ones go on for as long as they fit, the others happen once. */
enum { IDLE, WORKING, FAST, USED_UP, NEEDED, HAPPY, HELLO, WALK };

#ifdef __wasm__
#define LVGL_IMPORT(name) __attribute__((import_module("lvgl"), import_name(#name)))
#else
#define LVGL_IMPORT(name)
#endif
LVGL_IMPORT(lv_image_set_scale) void image_set_scale(int32_t obj, int32_t scale);
LVGL_IMPORT(lv_image_set_antialias) void image_set_antialias(int32_t obj, int32_t on);

enum { STAGE_X = -57, STAGE_Y = -72, STAGE_W = 55 };

/* A canvas of the art's own pixels, which the screen shows 3 or 4 times as big. */
static int stage;

static void stage_start(void)
{
    stage = ui_create(W_CANVAS, UI_ROOT);
    ui_set(stage, P_WIDTH, STAGE_W);
    image_set_antialias(stage, 0);
    ui_align(stage, ALIGN_CENTER, charm_px(STAGE_X), charm_px(STAGE_Y));
}

static void stage_size(int height, int scale)
{
    ui_set(stage, P_HEIGHT, height);
    image_set_scale(stage, scale * 256);
}

#ifndef ART

static void character_show(int account, int use)
{
    (void)use;
    static const signed char parts[][4] = {
        {18, 5, 19, 13}, {14, 10, 27, 5}, {20, 2, 4, 3}, {31, 2, 4, 3},
        {20, 18, 3, 4}, {25, 18, 3, 4}, {30, 18, 3, 4}, {34, 18, 3, 4},
    };
    stage_size(37, 4);
    cv_fill(stage, 0);
    for (unsigned i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        cv_rect(stage, parts[i][0], parts[i][1] + 8, parts[i][2], parts[i][3], 0, accents[account]);
    }
    cv_rect(stage, 22, 16, 2, 3, 0, 0);
    cv_rect(stage, 31, 16, 2, 3, 0, 0);
}
static void character_mood(int use) { (void)use; }
static void character_act(int use) { (void)use; }
static void character_screen(int state) { ui_set(stage, P_OPA, state == 2 ? 100 : 255); }
static void character_walk(void) {}
static void character_frame(void) {}

#else

struct scene {
    unsigned char account, use, x, y, w, h, count, first, last;   /* first to last can go round */
    const unsigned short *colors;
    const unsigned char *steps;    /* a picture and how long it stays, in 10 ms, for each frame */
    const unsigned char *packed;   /* the different pictures, two pixels in a byte */
};
#include ART

enum { ROUND_MS = 12000, REST_MS = 4000 };

static int character, mood, last_scene;
static const struct scene *playing;
static int frame, started_ms, resting, dimmed, walked, left;

/* ---- DEFLATE (RFC 1951): a scene's pictures into cells ---- */

static struct {
    const unsigned char *next;
    unsigned bits;
    int count;
} in;
struct codes {
    unsigned short count[16], symbols[288];
};

static int take(int n)
{
    while (in.count < n) {
        in.bits |= (unsigned)*in.next++ << in.count;
        in.count += 8;
    }
    int value = in.bits & ((1u << n) - 1);
    in.bits >>= n;
    in.count -= n;
    return value;
}

static void codes_from(struct codes *c, const unsigned char *lengths, int n)
{
    unsigned short start[16];
    for (int i = 0; i < 16; i++) c->count[i] = 0;
    for (int i = 0; i < n; i++) c->count[lengths[i]]++;
    c->count[0] = start[0] = 0;
    for (int i = 1; i < 16; i++) start[i] = start[i - 1] + c->count[i - 1];
    for (int i = 0; i < n; i++) {
        if (lengths[i]) c->symbols[start[lengths[i]]++] = (unsigned short)i;
    }
}

static int take_symbol(const struct codes *c)
{
    int code = 0, first = 0, index = 0;
    for (int n = 1;; n++) {
        code |= take(1);
        int count = c->count[n];
        if (code - count < first) return c->symbols[index + code - first];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
}

/* Only for streams from clawd.py: nothing here checks for broken ones. */
static void unpack(const unsigned char *packed)
{
    static const unsigned char order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    static struct codes text, distance;
    unsigned char lengths[320];
    unsigned char *out = cells;
    in.next = packed;
    in.bits = in.count = 0;
    for (int end = 0; !end;) {
        end = take(1);
        int texts = 288, distances = 30, type = take(2);
        if (!type) {   /* stored as it is, from the next byte */
            int length = in.next[0] | in.next[1] << 8;
            in.next += 4;
            in.bits = in.count = 0;
            while (length--) *out++ = *in.next++;
            continue;
        }
        if (type == 1) {
            for (int i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            for (int i = 0; i < 30; i++) lengths[288 + i] = 5;
        } else {
            texts = 257 + take(5);
            distances = 1 + take(5);
            int n = 4 + take(4);
            for (int i = 0; i < 19; i++) lengths[order[i]] = i < n ? (unsigned char)take(3) : 0;
            codes_from(&text, lengths, 19);
            for (int i = 0; i < texts + distances;) {
                int symbol = take_symbol(&text), again = 1;
                unsigned char length = (unsigned char)symbol;
                if (symbol == 16) length = lengths[i - 1], again = 3 + take(2);
                else if (symbol > 16) length = 0, again = symbol == 17 ? 3 + take(3) : 11 + take(7);
                while (again--) lengths[i++] = length;
            }
        }
        codes_from(&text, lengths, texts);
        codes_from(&distance, lengths + texts, distances);
        for (int symbol; (symbol = take_symbol(&text)) != 256;) {
            if (symbol < 256) {
                *out++ = (unsigned char)symbol;
                continue;
            }
            symbol -= 257;
            int extra = symbol < 8 || symbol == 28 ? 0 : symbol / 4 - 1;
            int length = symbol == 28 ? 258 : symbol < 8 ? 3 + symbol : 3 + ((4 + symbol % 4) << extra) + take(extra);
            symbol = take_symbol(&distance);
            extra = symbol < 4 ? 0 : symbol / 2 - 1;
            const unsigned char *from = out - 1 - (symbol < 4 ? symbol : ((2 + symbol % 2) << extra) + take(extra));
            while (length--) *out++ = *from++;
        }
    }
}

/* ---- Playing ---- */

static void draw_frame(void)
{
    const struct scene *s = playing;
    unsigned short row[STAGE_W];
    int cell = s->steps[2 * frame] * s->w * s->h;
    cv_fill(stage, 0);
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++, cell++) {
            row[left ? s->w - 1 - x : x] = s->colors[cells[cell / 2] >> (cell % 2 * 4) & 15];
        }
        cv_pixels(stage, left ? STAGE_W - s->x - s->w : s->x, s->y + y, s->w, 1, row, s->w * 2);
    }
}

static void wait_frame(int ms) { sys_timer(FRAME, ms, 0); }

/* The next scene for this, in turn. False without any. */
static int play(int use)
{
    const int count = sizeof(scenes) / sizeof(scenes[0]);
    int next = last_scene;
    do {
        next = (next + 1) % count;
        if (scenes[next].account != character || scenes[next].use != use) continue;
        if (playing != &scenes[next]) unpack(scenes[next].packed);
        playing = &scenes[next];
        last_scene = next;
        frame = resting = 0;
        started_ms = sys_millis();
        draw_frame();
        wait_frame(playing->steps[1] * 10);
        return 1;
    } while (next != last_scene);
    return 0;
}

/* Every scene's first picture is the character standing. */
static void rest(void)
{
    resting = 1;
    frame = 0;
    draw_frame();
    if (!dimmed) wait_frame(REST_MS + sys_millis() % REST_MS);
}

static void character_frame(void)
{
    if (resting) {
        play(mood);
        return;
    }
    int again = playing->use == mood && mood != IDLE && sys_millis() - started_ms < ROUND_MS;
    frame = again && frame == playing->last ? playing->first : frame + 1;
    if (frame == playing->count) {
        if (dimmed || mood == IDLE || !play(mood)) rest();
        return;
    }
    if (dimmed) {
        walked += left ? -2 : 2;
        ui_align(stage, ALIGN_CENTER, charm_px(STAGE_X + walked), charm_px(STAGE_Y));
    }
    draw_frame();
    wait_frame(playing->steps[2 * frame + 1] * 10);
}

/* Something that happens once, now. */
static void character_act(int use)
{
    if (!dimmed) play(use);
}

/* What it does from here on. A scene that no longer fits ends first. */
static void character_mood(int use)
{
    int was = mood;
    mood = use;
    if (resting && was != use && !dimmed) character_frame();
}

static void character_show(int account, int use)
{
    character = account;
    mood = use;
    stage_size(account == CLAUDE ? 37 : 48, account == CLAUDE ? 4 : 3);
    if (!play(HELLO)) rest();
}

/* A few steps each minute while the screen is dim, so it never stands on the same pixels for long. */
static void character_walk(void)
{
    if (walked > 24 || walked < -24) left = walked > 0;
    if (!play(WALK)) play(FAST);
}

/* As EV_SCREEN says: 0 off, 1 lit, 2 dim. */
static void character_screen(int state)
{
    sys_timer_stop(FRAME);
    dimmed = state == 2;
    ui_set(stage, P_OPA, dimmed ? 100 : 255);
    if (dimmed) {
        character_walk();
    } else if (state) {
        walked = left = 0;
        ui_align(stage, ALIGN_CENTER, charm_px(STAGE_X), charm_px(STAGE_Y));
        if (!play(mood)) play(IDLE);
    }
}

#endif
