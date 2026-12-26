/* Compares apps/bounce/game.h with the original game, tick by tick.
 * The original's own code runs in original.h: its level loader, object classes, ball, collision, paging and main loop (0x8214).
 * Only drawing, the counters, sound output and the keys are host code.
 *
 *   gcc -std=gnu11 -O2 -DBOUNCE_DATA='"DATA_H"' tools/amulet/bounce/compare.c -lm -o OUT
 *   OUT Bounce.app [step|play] [first [last]]
 *
 * DATA_H is the data.h that `amulet bounce` makes, and Bounce.app is in the same .sis file (convert.py's --original writes it).
 *
 * step: before each tick the port takes over the original's state, so each difference is reported where it starts, and the run
 *       goes on. Every object is visited.
 * play: both run on their own from the level's start with the same keys. The first difference ends the level.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include BOUNCE_DATA
#include "../../../apps/bounce/game.h"
#include "original.h"

static uint32_t world, ball, effect, registry;
static int d_lives, d_score, d_over, d_done, d_sound, d_rings, keys;

static void h_nop(void) {}
static void h_key(void) { R[0] = (uint32_t)(R[1] == 1 ? !!(keys & KEY_JUMP) : R[1] == 2 ? !!(keys & KEY_LEFT) : R[1] == 3 ? !!(keys & KEY_RIGHT) : 0); }
static void h_lives_dec(void) { d_lives--; }
static void h_lives_inc(void) { if (d_lives < MAX_LIVES) d_lives++; }
static void h_lives(void) { R[0] = (uint32_t)d_lives; }
static void h_max_rings(void) { R[0] = 20; }
static void h_score(void) { d_score += (int)R[1]; }
static void h_sound(void) { if (d_sound < 0 || sound_priority((int)R[1]) >= sound_priority(d_sound)) d_sound = (int)R[1]; }
static void h_over(void) { d_over = 1; }
static void h_done(void) { d_done = 1; }
static void h_object(void) { R[0] = original_alloc(0x40); }

/* 0x78a4 builds the world; this does the same without windows and bitmaps. */
static void original_start(int li, int start_lives)
{
    original_brk = 0x1000;
    trap_n = 0;
    hook(0x5920, h_key); hook(0x59bc, h_nop); hook(0x59c8, h_nop);
    hook(0x71a0, h_nop); hook(0x71ac, h_nop); hook(0x729c, h_nop); hook(0x7158, h_nop); hook(0x714c, h_nop);
    hook(0x7164, h_lives_dec); hook(0x7170, h_lives_inc); hook(0x717c, h_lives); hook(0x7194, h_max_rings);
    hook(0x11b20, h_score); hook(0x12080, h_sound); hook(0x88c8, h_nop);
    hook(0x1f6c, h_object); hook(0x3ed8, h_nop); hook(0x94e8, h_nop); hook(0x9438, h_nop);
    hook(0xb988, h_nop); hook(0xe318, h_over); hook(0xe330, h_done);

    uint32_t none = original_alloc(0x400), stats = original_alloc(0x5c), flow = original_alloc(8), table = original_alloc(0x20);
    w32(flow, table);
    w32(table + 8, IMG + 0xe318 - 0x7c + 1);
    w32(table + 12, IMG + 0xe330 - 0x7c + 1);
    world = original_alloc(0x3b8);
    CALL(0x7798, world, none, flow, none);
    w32(world + 0x3c, none);
    w32(world + 0x84, stats);
    registry = CALL(0xabe4, stats);
    w32(world + 0x90, registry);
    effect = CALL(0x10f48, stats);
    w32(world + 0x88, effect);
    for (uint32_t at = 0x60; at <= 0x78; at += 4) {
        uint32_t list = original_alloc(12);
        w32(list, 500);
        w32(list + 8, original_alloc(1400 * 4));
        w32(world + at, list);
    }
    ball = CALL(0x3c8, world + 0xf4, world, none, r32(world + 0x60), effect, none);
    w32(world + 0x7c, ball);
    w32(world + 0x94, none);
    w32(world + 0x8c, CALL(0x12330, none, effect, ball, none, stats, registry, world, none));

    d_lives = start_lives;
    d_score = d_over = d_done = 0;
    stream_p = levels[li];
    stream_left = 1 << 20;
    CALL(0x926c, world, none);
    CALL(0x10fc0, effect);
    CALL(0x1c64, ball, world + 0x30, r32(world + 0xfc));   /* 0x9688 */
    CALL(0xea4, ball);
    w32(world + 0xcc, 0);
    w32(world + 0xec, 0);
    w32(world + 0xf0, 0);
    d_sound = -1;
    d_rings = (int)r32(registry + 8);
}

typedef struct {
    double x, y, vx, vy;     /* top-left corner and velocity */
    int size, state, kind, death, gate, mode, timer, rings, score, lives, frame, over, done, sound;
} snap_t;

static snap_t original_snap(void)
{
    uint32_t shape = r32(ball + 0x3c);
    snap_t s = {rdbl(ball + 0x28), rdbl(ball + 0x30), rdbl(ball + 8), rdbl(ball + 0x10),
                (int)(2 * r32(shape + 0x14) + r32(shape + 0x18) - 2), (int)r32(ball + 0x40), (int)r32(ball + 0x5c),
                (int)r32(ball + 0x58), (int)r32(ball + 0x220), (int)r32(effect + 4), (int)r32(effect + 8),
                d_rings - (int)r32(registry + 12), d_score, d_lives, (int)r32(world + 0xcc), d_over, d_done, d_sound};
    return s;
}

static snap_t port_snap(void)
{
    static const int kind[] = {2, 0, 1};
    snap_t s = {ball_x, ball_y, speed_x, speed_y, ball_size, ball_state, kind[growing + 1], dying, since_jump,
                power, power_left, rings_left, score, lives, frame, lives < 0, level_done, sound};
    return s;
}

/* The port's state becomes the original's. */
static void port_take(const snap_t *s)
{
    set_size(s->size);
    ball_state = s->state; growing = s->kind == 1 ? 1 : s->kind == 2 ? -1 : 0; dying = s->death;
    ball_x = s->x; ball_y = s->y;
    speed_x = s->vx; speed_y = s->vy;
    since_jump = s->gate; power = s->mode; power_left = s->timer;
    score = s->score; lives = s->lives; frame = s->frame;
    page_x = -(int)r32(world + 0xd0); page_y = -(int)r32(world + 0xd4);
    spike_turn = (int)r32(world + 0xec);
    belt_before = rdbl(ball + 0x218);
    power_touched = (int)r32(ball + 0x228);
    uint32_t shape = r32(ball + 0x3c);
    pixel_x = (int)r32(shape + 4); pixel_y = (int)r32(shape + 8);
    last_x = (int)r32(shape + 12); last_y = (int)r32(shape + 16);
    uint32_t all = r32(world + 0x54);
    rings_left = 1;                               /* so that open_page() doesn't move the exit */
    open_page(page_x, page_y);
    view_x = (int)r32(world + 0xd8);
    rings_left = s->rings;
    level_done = (int)r32(world + 0x100);
    for (int i = 0; i < object_count; i++) {
        object_t *o = &objects[i];
        uint32_t d = r32(all + 4 * (uint32_t)i);
        if (moves(o)) { o->x = (short)r32(d + 4); o->y = (short)r32(d + 8); }
        if (moves(o)) o->dir = (signed char)(o->step_x ? (int)r32(d + 0x24) / o->step_x : o->step_y ? (int)r32(d + 0x28) / o->step_y : 0);
        if (is_ring(o)) o->gone = (unsigned char)r32(d + 0x14);
        if (o->type == BONUS) o->gone = r32(d + 0x1c) != 0;
        if (o->type == EXIT) { o->h = (short)(r32(d + 16) - r32(d + 8)); exit_open = rdbl(d + 0x18); o->gone = !rings_left && !r32(d + 0x14); }
    }
    uint32_t spawn_at = r32(ball + 0x38);
    spawn_big = (int)r32(ball + 0x60);
    if (spawn_at != world + 0x30) for (int i = 0; i < object_count; i++) {
        if (r32(all + 4 * (uint32_t)i) + 0x14 != spawn_at) continue;
        spawn_x = middle(objects[i].x, objects[i].w);
        spawn_y = middle(objects[i].y, objects[i].h);
    }
    look_around();
}

static int same(double a, double b) { return !memcmp(&a, &b, sizeof a); }

/* Names the first field that differs, or 0. */
static const char *differs(const snap_t *a, const snap_t *b)
{
    if (a->over != b->over) return "game over";
    if (a->done != b->done) return "level done";
    if (a->death != b->death) return "death";
    if (a->lives != b->lives) return "lives";
    if (a->rings != b->rings) return "rings";
    if (a->score != b->score) return "score";
    if (a->size != b->size || a->state != b->state || a->kind != b->kind) return "size";
    if (a->mode != b->mode || a->timer != b->timer) return "power";
    if (a->gate != b->gate) return "jump";
    if (a->frame != b->frame) return "frame";
    if (!same(a->x, b->x) || !same(a->y, b->y)) return "position";
    if (a->sound != b->sound) return "sound";
    if (!same(a->vx, b->vx) || !same(a->vy, b->vy)) return "velocity";
    return 0;
}

static const char *page_differs(void)
{
    uint32_t list = r32(world + 0x60), all = r32(world + 0x54);
    if (page_x != -(int)r32(world + 0xd0) || page_y != -(int)r32(world + 0xd4) || view_x != (int)r32(world + 0xd8)) return "page";
    if (page_count != (int)r32(list + 4)) return "page list";
    for (int i = 0; i < page_count; i++) {
        const object_t *o = &objects[page[i]];
        uint32_t d = r32(all + 4 * (uint32_t)page[i]);
        if (d != r32(r32(list + 8) + 4 * (uint32_t)i)) return "page list";
        if (!moves(o) && o->type != EXIT) continue;
        if (o->x != (int)r32(d + 4) || o->y != (int)r32(d + 8) || o->h != (int)(r32(d + 16) - r32(d + 8))) {
            static char text[80];
            snprintf(text, sizeof text, "place of #%d type %d: port %d,%d h %d, original %d,%d h %d", page[i], o->type,
                     o->x, o->y, o->h, (int)r32(d + 4), (int)r32(d + 8), (int)(r32(d + 16) - r32(d + 8)));
            return text;
        }
    }
    return 0;
}

static unsigned seed = 1;
static int roll(int n) { seed = seed * 1103515245u + 12345u; return (int)(seed >> 16 & 0x7fff) % n; }

/* Holds random keys for random times; mostly rolls one way and jumps. */
static int left_for, held;
static int random_keys(void)
{
    if (left_for-- <= 0) {
        static const int choice[] = {2, 2, 6, 6, 6, 1, 5, 5, 4, 0, 3};   /* KEY_ */
        held = choice[roll(sizeof choice / sizeof *choice)];
        left_for = 5 + roll(250);
    }
    return held;
}

/* Puts the original's ball beside a random object, so that every object is met. */
static void visit(void)
{
    const object_t *o = &objects[roll(object_count)];
    if (roll(10) == 0) {   /* every ring is in, so the exit opens */
        for (int i = 0; i < object_count; i++) {
            if (is_ring(&objects[i])) w32(r32(r32(world + 0x54) + 4 * (uint32_t)i) + 0x14, 1);
            if (objects[i].type == EXIT) o = &objects[i];
        }
        w32(registry + 12, r32(registry + 8));
        CALL(0xac6c, registry);
    } else
    if (roll(3) == 0 || o->type == BRICK) while ((o = &objects[roll(object_count)])->type == BRICK && roll(8));
    double x = o->x + roll(o->w + 40) - 28, y = o->y + roll(o->h + 40) - 28;
    uint32_t p = original_alloc(16);
    wdbl(p, x); wdbl(p + 8, y);
    CALL(0x894, ball, p);
    wdbl(ball + 8, (roll(201) - 100) / 50.0);
    wdbl(ball + 16, (roll(201) - 100) / 50.0);
    CALL(0x8f34, world);
    CALL(0x790, ball);
}

static void print(const char *who, const snap_t *s)
{
    printf("    %-8s x %.6f y %.6f v %.6f %.6f size %d/%d/%d death %d jump %d power %d/%d rings %d score %d lives %d sound %d\n", who,
           s->x, s->y, s->vx, s->vy, s->size, s->state, s->kind, s->death, s->gate, s->mode, s->timer, s->rings, s->score, s->lives, s->sound);
}

int main(int argc, char **argv)
{
    if (argc < 2 || !original_load(argv[1])) { fprintf(stderr, "usage: compare Bounce.app [step|play] [first [last]]\n"); return 1; }
    int stepping = argc < 3 || !strcmp(argv[2], "step");
    int first = argc > 3 ? atoi(argv[3]) : 1, last = argc > 4 ? atoi(argv[4]) : argc > 3 ? first : 21;
    if (first < 1 || last > LEVELS || (argc > 2 && !stepping && strcmp(argv[2], "play"))) { fprintf(stderr, "No such mode or level.\n"); return 1; }
    int ticks = 0, bad = 0;
    for (int li = first - 1; li < last; li++) for (int run = 0; run < (stepping ? 3 : 6); run++) {
        seed = (unsigned)(li * 100 + run + 1);
        left_for = held = 0;
        int shown = 0, level_bad = 0, t, deaths = 0, best = 0, exits = 0;
        original_start(li, 3);
        lives = 3;
        score = 0;
        load_level(levels[li]);
        int cheats = run % 3 == 2;
        unhurt = cheats;
        w32(ball + 0x54, (uint32_t)cheats);
        for (t = 0; t < (stepping ? 4000 : 20000); t++) {
            if (stepping) {
                if (d_over || d_done) original_start(li, 3), w32(ball + 0x54, (uint32_t)cheats);
                if (t % 40 == 0 && !(int)r32(ball + 0x58)) visit();
                d_over = d_done = 0;
                d_sound = -1;
                snap_t s = original_snap();
                load_level(levels[li]);
                unhurt = cheats;
                port_take(&s);
            }
            snap_t before = original_snap();
            const char *what = page_differs();
            if (what && level_bad < 1000) goto report;
            keys = random_keys();
            keys_held = keys;
            sound = d_sound = -1;
            CALL(0x8214, world);
            tick();
            snap_t a = original_snap(), b = port_snap();
            ticks++;
            if (a.death == 200) deaths++;
            exits += a.done;
            if (d_rings - a.rings > best) best = d_rings - a.rings;
            if ((what = differs(&a, &b)) || (what = page_differs())) {
        report:
                bad++; level_bad++;
                if (shown++ < 4) {
                    snap_t x = original_snap(), y = port_snap();
                    printf("L%d run %d tick %d: %s, keys %d, page %d,%d (original %d,%d)\n", li + 1, run, t, what, keys, page_x, page_y,
                           -(int)r32(world + 0xd0), -(int)r32(world + 0xd4));
                    print("before", &before); print("original", &x); print("port", &y);
                }
                if (!stepping) break;
            }
            if (!stepping && (d_over || d_done)) break;
        }
        printf("L%d run %d: %d ticks, %d differ, %d deaths, %d rings, %d exits\n", li + 1, run, t, level_bad, deaths, best, exits);
    }
    printf("%s: %d ticks compared, %d differ\n", bad ? "DIFFERENT" : "SAME", ticks, bad);
    return bad != 0;
}
