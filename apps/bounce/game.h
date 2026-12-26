#pragma once
#include <stdint.h>
/* Bounce's rules: the levels, the ball and what it touches. They follow Nokia's game for Series 60 to the last bit of its
 * doubles, which tools/amulet/bounce/compare.c checks against its own code. A comment such as 0xb60 is the place of the same
 * function in Bounce.app. All lengths are in the original's pixels, and all times in its ticks.
 *
 * Nothing here draws, plays or saves: bounce.c does, and reads what it needs from the variables below. */

enum { TICK_HZ = 128 };                           /* 0x78d8 */
enum { FRAME_TICKS = 6 };                         /* the original draws, and does what is slow, every sixth tick */
enum { VIEW_W = 176, VIEW_H = 168 };
enum { PAGE_W = 2 * VIEW_W, PAGE_STEP = 144 };    /* a page is as high as the view, and overlaps the next one */
enum { SMALL = 16, BIG = 24 };                    /* the ball's sizes */
enum { MAX_LIVES = 5, MAX_SCORE = 1000000 };
enum { RING_POINTS = 500, CHECKPOINT_POINTS = 200, LIFE_POINTS = 1000, EXIT_POINTS = 5000 };
enum { POWER_TICKS = 2400, DEATH_TICKS = 200 };
enum { EXIT_H = 24, CONVEYOR_H = 12 };

/* The object types of the level files. */
enum { BRICK, BRICK_SLOPE, RING, MOVING_SPIKE, SPIKE, CONVEYOR, BIGGER, SMALLER, WATER, EXIT, PLATFORM, RUBBER, SUCKER, BLOWER, BONUS,
       INVERSE, RUBBER_SLOPE, HACCEL, VACCEL, BIG_RING };

/* The original's sounds, in its order. */
enum { SOUND_BOUNCE, SOUND_BIG_BOUNCE, SOUND_BONUS, SOUND_POWER, SOUND_BIGGER, SOUND_SMALLER, SOUND_RING, SOUND_DEATH, SOUND_END,
       SOUND_START, NO_SOUND = -1 };

enum { KEY_LEFT = 1, KEY_RIGHT = 2, KEY_JUMP = 4 };

/* variant: which way it points, or a bonus's kind (0 checkpoint, 1 life). For what moves, home is where its line starts, step
 * goes along it, length counts its steps and dir is 1 on the way out and -1 back. */
typedef struct {
    unsigned char type, variant, gone;
    signed char dir;
    short x, y, w, h;
    short home_x, home_y, step_x, step_y, length, phase;
    int gone_at;                                  /* clock */
} object_t;

typedef struct {
    short x1, y1, x2, y2;
} box_t;

static object_t objects[MAX_OBJECTS];
static box_t boxes[MAX_OBJECTS];                  /* all the room each of them ever takes */
static int object_count, level_top, level_bottom;
static int lives, score, rings_left;
static int clock;                                 /* ticks since the level started */
static int frame;                                 /* the same, but a lost life starts it again */
static int level_done;                            /* the ball is through the open exit */

/* The page: only its objects move and touch the ball. */
static short page[MAX_OBJECTS];
static box_t page_boxes[MAX_OBJECTS];             /* theirs of boxes, side by side: look_around() reads them all the time */
static int page_count, page_x, page_y, page_opened; /* page_opened: at which frame */
static int view_x;                                /* the view's column on it */
static int spike_turn;
static double exit_open;                          /* how far its door has slid */

/* The ball. */
static double ball_x, ball_y, speed_x, speed_y;   /* its top left corner, and pixels a tick */
static int pixel_x, pixel_y, last_x, last_y;      /* the corner's pixel, now and before it last changed */
static int ball_size;
static enum { IS_SMALL, IS_BIG, IS_CHANGING } ball_state;
static int growing;                               /* 1, 0 or -1 */
static int dying;                                 /* ticks until the next life */
static int since_jump;                            /* ticks, and parts of ticks, since the jump key was held */
static int spawn_x, spawn_y, spawn_big;           /* its center after a lost life */
static const object_t *checkpoint;
static enum { NO_POWER, POWER_INVERSE, POWER_SPEED, POWER_JUMP } power;
static int power_left, power_touched;
static int unhurt;                                /* a cheat: spikes don't burst the ball, and throw it up */

static int keys_held, keys_tapped;                /* a key let go before the tick still counts once */

/* What the ball touches, for each side clockwise from the top. */
enum { TOP, TOP_RIGHT, RIGHT, BOTTOM_RIGHT, BOTTOM, BOTTOM_LEFT, LEFT, TOP_LEFT, SIDES };
static enum { NOTHING, WET, SOLID, BOUNCY } touching[SIDES];
static double push_x[SIDES], push_y[SIDES];       /* how fast that surface moves */
static int event;                                 /* the object type that does something to the ball, or 0 */
static int in_water, in_wind;
static double wind_x, wind_y;
static double belt, belt_before;                  /* how fast the ground moves sideways */

/* ---- Sound ---- */

static int sound = NO_SOUND;                      /* what to play next */

static int sound_priority(int id) { return id == NO_SOUND ? -1 : id <= SOUND_BIG_BOUNCE ? 0 : id < SOUND_END ? 1 : 2; }

/* 0x12080 */
static void play(int id)
{
    if (sound_priority(id) >= sound_priority(sound)) sound = id;
}

/* ---- Objects ---- */

static int moves(const object_t *o) { return o->type == MOVING_SPIKE || o->type == PLATFORM; }
static int is_ring(const object_t *o) { return o->type == RING || o->type == BIG_RING; }
static int is_spike(int type) { return type == SPIKE || type == MOVING_SPIKE; }
static int is_slope(const object_t *o) { return o->type == BRICK_SLOPE || o->type == RUBBER_SLOPE; }

/* TRect::Center() rounds toward zero. */
static int middle(int corner, int size) { return (2 * corner + size) / 2; }

/* How long what moves takes for a step. */
static int step_ticks(const object_t *o) { return o->type == MOVING_SPIKE ? 2 : 8; }

static void show_door(object_t *exit) { exit->h = (short)(EXIT_H - (int)exit_open); }

/* 0xed08: a place on the line depends on the tick alone. 0x68d4: the exit opens once all rings are in. */
static void move_object(object_t *o)
{
    const double door_speed = 0.48, door_way = 20.0;
    if (o->type == EXIT && !rings_left && !o->gone) {
        if (exit_open < door_way) exit_open += door_speed;
        show_door(o);
    }
    if (!moves(o) || o->length <= 0) return;
    int round = 2 * o->length, at = (frame / step_ticks(o) + o->phase) % round;
    if (at < 0) at += round;
    o->dir = at < o->length ? 1 : -1;
    if (o->dir < 0) at = round - at;
    o->x = (short)(o->home_x + o->step_x * at);
    o->y = (short)(o->home_y + o->step_y * at);
}

/* 0x8262: platforms and the exit move with each tick. 0x8320: spikes only here, when two more of what moves on the page have their
 * turn. */
static void move_objects(void)
{
    int movers = 0, nth = 0;
    for (int i = 0; i < page_count; i++) {
        object_t *o = &objects[page[i]];
        movers += moves(o);
        if (o->type == PLATFORM || o->type == EXIT) move_object(o);
    }
    if (frame % FRAME_TICKS || !movers) return;
    int turn = ++spike_turn % ((movers + 1) / 2);
    for (int i = 0; i < page_count; i++) {
        object_t *o = &objects[page[i]];
        if (moves(o) && nth++ / 2 == turn) move_object(o);
    }
}

static box_t box_of(const object_t *o)
{
    box_t b = {o->x, o->y, o->x, o->y};
    if (moves(o)) {
        int dx = o->step_x * o->length, dy = o->step_y * o->length;
        b.x1 = (short)(o->home_x + (dx < 0 ? dx : 0));
        b.y1 = (short)(o->home_y + (dy < 0 ? dy : 0));
        b.x2 = (short)(o->home_x + (dx > 0 ? dx : 0));
        b.y2 = (short)(o->home_y + (dy > 0 ? dy : 0));
    }
    b.x2 += o->w;
    b.y2 += o->type == EXIT ? EXIT_H : o->h;
    return b;
}

/* 0x7fec */
static void open_page(int x, int y)
{
    page_x = x;
    page_y = y;
    page_opened = frame;
    page_count = 0;
    for (int i = 0; i < object_count; i++) {
        const box_t *b = &boxes[i];
        if (b->x1 >= x + PAGE_W || b->x2 <= x || b->y1 >= y + VIEW_H || b->y2 <= y || b->x1 >= b->x2 || b->y1 >= b->y2) continue;
        page_boxes[page_count] = *b;
        page[page_count++] = (short)i;
    }
    for (int i = 0; i < page_count; i++) move_object(&objects[page[i]]);
}

/* ---- What the ball touches ---- */

static int inside(const object_t *o, int x, int y)
{
    x -= o->x;
    y -= o->y;
    if (x < 0 || y < 0 || x >= o->w || y >= o->h) return 0;
    if (!is_slope(o)) return 1;
    if (o->variant == 1 || o->variant == 2) x = o->w - 1 - x;   /* 0x6134: from the right angle */
    if (o->variant >= 2) y = o->h - 1 - y;
    return x + y < o->w;
}

/* The ball's outline for its size (0xf2b8): eight points, clockwise from the top edge's left end. Its corners are 32 % of its size.
 * Point n and the next one are the ends of side n. */
static int outline_x[SIDES], outline_y[SIDES];

static void set_size(int size)
{
    int r = (size + 2) * 32 / 100, last = size - 1;
    const int at[4] = {0, r - 1, size - r, last};
    static const unsigned char xs[SIDES] = {1, 2, 3, 3, 2, 1, 0, 0}, ys[SIDES] = {0, 0, 1, 2, 3, 3, 2, 1};
    ball_size = size;
    for (int i = 0; i < SIDES; i++) {
        outline_x[i] = at[xs[i]];
        outline_y[i] = at[ys[i]];
    }
}

/* 0xf4a8: the first side with both ends in the object, the straight ones first; -1 if none. */
static int side_inside(const object_t *o)
{
    unsigned in = 0;
    for (int i = 0; i < SIDES; i++) in |= (unsigned)inside(o, pixel_x + outline_x[i], pixel_y + outline_y[i]) << i;
    if (!in) return -1;
    in &= in >> 1 | in << 7;
    for (int i = 0; i < 2 * SIDES; i += 2) {
        int side = i % SIDES + i / SIDES;
        if (in >> side & 1) return side;
    }
    return -1;
}

/* The side at a point of the ball. 0xf724: on a point of the outline it is a side that ends there, a straight one if the ball last
 * moved along one axis. 0xf918: elsewhere, the nearer one. */
static int side_at(int x, int y)
{
    for (int side = pixel_x != last_x && pixel_y != last_y; side < SIDES; side += 2) {
        int next = (side + 1) % SIDES;
        if ((x == outline_x[side] && y == outline_y[side]) || (x == outline_x[next] && y == outline_y[next])) return side;
    }
    int half = (ball_size - 1) / 2, r = outline_x[0] + 1;
    int left = outline_x[0] - x, right = x - outline_x[1], top = outline_y[7] - y, bottom = y - outline_y[6];
    if (left < 0 && right < 0 && y != half) return y < half ? TOP : BOTTOM;
    if (top < 0 && bottom < 0 && x != half) return x < half ? LEFT : RIGHT;
    if (left >= 0 && bottom >= 0 && left + bottom < r) return BOTTOM_LEFT;
    if (right >= 0 && bottom >= 0 && right + bottom < r) return BOTTOM_RIGHT;
    if (right >= 0 && top >= 0 && right + top < r) return TOP_RIGHT;
    if (left >= 0 && top >= 0 && left + top < r) return TOP_LEFT;
    return -1;
}

/* 0xf414: no side is in the object, but one of its corners (0x117d8, 0x620c) may be in the ball. */
static int side_at_corner(const object_t *o)
{
    /* Bit 0: right. Bit 1: bottom. */
    static const unsigned char box[4] = {0, 1, 3, 2}, slope[4][3] = {{0, 1, 2}, {0, 1, 3}, {1, 2, 3}, {0, 2, 3}};
    for (int i = is_slope(o) ? 2 : 3; i >= 0; i--) {
        int at = is_slope(o) ? slope[o->variant][i] : box[i];
        int x = o->x - pixel_x + (at & 1 ? o->w - 1 : 0), y = o->y - pixel_y + (at & 2 ? o->h - 1 : 0);
        if (x < 0 || x >= ball_size || y < 0 || y >= ball_size) continue;
        int side = side_at(x, y);
        if (side >= 0) return side;
    }
    return -1;
}

/* 0xf304, 0x11120 */
static void touch_shape(const object_t *o)
{
    if (pixel_x + ball_size <= o->x || pixel_x >= o->x + o->w || pixel_y + ball_size <= o->y || pixel_y >= o->y + o->h) return;
    if ((o->type == WATER || o->type == SUCKER || o->type == BLOWER) &&
        inside(o, middle(pixel_x, ball_size), middle(pixel_y, ball_size))) {
        if (o->type == WATER) in_water = 1;
        else {                                    /* 0x4290, 0x42b4 */
            const double force = o->type == SUCKER ? -0.05 : 0.1;
            in_wind = 1;
            wind_x = o->variant == 1 ? -force : o->variant == 3 ? force : 0.0;
            wind_y = o->variant == 0 ? force : o->variant == 2 ? -force : 0.0;
        }
    }
    /* By type: how solid it is, and which event wins (0x111bc). */
    static const unsigned char solid[] = {
        [BRICK] = SOLID, [BRICK_SLOPE] = SOLID, [RING] = NOTHING, [MOVING_SPIKE] = SOLID, [SPIKE] = SOLID, [CONVEYOR] = SOLID,
        [BIGGER] = SOLID, [SMALLER] = SOLID, [WATER] = WET, [EXIT] = SOLID, [PLATFORM] = SOLID, [RUBBER] = BOUNCY, [INVERSE] = SOLID,
        [HACCEL] = SOLID, [RUBBER_SLOPE] = BOUNCY, [VACCEL] = SOLID, [BIG_RING] = NOTHING};
    static const unsigned char rank[] = {
        [BIGGER] = 1, [SMALLER] = 2, [INVERSE] = 3, [HACCEL] = 4, [VACCEL] = 5, [SPIKE] = 6, [MOVING_SPIKE] = 6, [BIG_RING] = 0};
    if (!solid[o->type]) return;
    int side = side_inside(o);
    if (side < 0) side = side_at_corner(o);
    if (side < 0) return;
    if (rank[o->type] > rank[event]) event = o->type;
    if (touching[side] < solid[o->type]) touching[side] = solid[o->type];
    const double belt_speed = 0.48;
    if (o->type == CONVEYOR) push_x[side] += o->variant ? belt_speed : -belt_speed;
    if (moves(o)) {
        double speed = (double)o->dir / step_ticks(o);
        push_x[side] += o->step_x * speed;
        push_y[side] += o->step_y * speed;
    }
}

/* The bricks in rings and machines. slope: a slope's variant, or -1. */
static const struct {
    unsigned char type, variant, x, y, w, h;
    signed char slope;
} parts[] = {
    {RING, 0, 0, 6, 4, 2, -1}, {RING, 0, 20, 6, 4, 4, -1}, {RING, 1, 8, 0, 2, 4, -1}, {RING, 1, 6, 20, 4, 4, -1},
    {BIG_RING, 0, 0, 4, 4, 3, -1}, {BIG_RING, 0, 30, 4, 4, 3, -1}, {BIG_RING, 1, 6, 0, 3, 4, -1}, {BIG_RING, 1, 6, 30, 3, 4, -1},
    {BLOWER, 0, 0, 0, 40, 40, -1}, {BLOWER, 1, 35, 0, 40, 40, -1}, {BLOWER, 2, 0, 35, 40, 40, -1}, {BLOWER, 3, 0, 0, 40, 40, -1},
    {SUCKER, 0, 0, 0, 20, 60, -1}, {SUCKER, 0, 40, 0, 20, 60, -1}, {SUCKER, 0, 0, 60, 20, 20, 0}, {SUCKER, 0, 40, 60, 20, 20, 1},
    {SUCKER, 1, 60, 0, 60, 20, -1}, {SUCKER, 1, 60, 40, 60, 20, -1}, {SUCKER, 1, 40, 0, 20, 20, 1}, {SUCKER, 1, 40, 40, 20, 20, 2},
    {SUCKER, 2, 40, 60, 20, 60, -1}, {SUCKER, 2, 0, 60, 20, 60, -1}, {SUCKER, 2, 40, 40, 20, 20, 2}, {SUCKER, 2, 0, 40, 20, 20, 3},
    {SUCKER, 3, 0, 40, 60, 20, -1}, {SUCKER, 3, 0, 0, 60, 20, -1}, {SUCKER, 3, 60, 40, 20, 20, 3}, {SUCKER, 3, 60, 0, 20, 20, 0},
};

static void touch_parts(const object_t *o)
{
    for (unsigned i = 0; i < sizeof parts / sizeof *parts; i++) {
        if (parts[i].type != o->type || parts[i].variant != o->variant) continue;
        object_t part = {.type = parts[i].slope < 0 ? BRICK : BRICK_SLOPE, .variant = (unsigned char)(parts[i].slope < 0 ? 0 : parts[i].slope),
                         .x = (short)(o->x + parts[i].x), .y = (short)(o->y + parts[i].y), .w = parts[i].w, .h = parts[i].h};
        touch_shape(&part);
    }
}

static void add_score(int points) { score = (score + points) % MAX_SCORE; }   /* 0x11a54 */

static void take(object_t *o, int points, int id)
{
    o->gone = 1;
    o->gone_at = clock;
    add_score(points);
    play(id);
}

/* Rings, bonuses and the exit, which the ball's center has to reach. */
static void pick_up(object_t *o)
{
    if (o->gone) return;
    int x = middle(pixel_x, ball_size), y = middle(pixel_y, ball_size);
    int dx = x - middle(o->x, o->w), dy = y - middle(o->y, o->h);
    if (is_ring(o)) {                             /* 0xa9a8: through its middle */
        if (!inside(o, x, y) || (o->w > o->h ? dy : dx)) return;
        take(o, RING_POINTS, SOUND_RING);
        rings_left--;
    } else if (o->type == BONUS) {                /* 0x10e0a */
        enum { REACH = 30 };
        if (dx * dx + dy * dy > REACH * REACH) return;
        take(o, o->variant ? LIFE_POINTS : CHECKPOINT_POINTS, SOUND_BONUS);
        if (o->variant) {
            if (lives < MAX_LIVES) lives++;
            return;
        }
        checkpoint = o;                           /* 0x1f30 */
        spawn_x = middle(o->x, o->w);
        spawn_y = middle(o->y, o->h);
        spawn_big = ball_state == IS_BIG;
    } else if (o->type == EXIT) {                 /* 0x6a4c: the whole door counts, however far it is open */
        if (rings_left || x < o->x || x >= o->x + o->w || y < o->y || y >= o->y + EXIT_H) return;
        take(o, EXIT_POINTS, NO_SOUND);
        level_done = 1;
    }
}

/* 0x790 */
static void look_around(void)
{
    for (int i = 0; i < SIDES; i++) {
        touching[i] = NOTHING;
        push_x[i] = push_y[i] = 0.0;
    }
    event = in_water = in_wind = 0;
    int x1 = pixel_x, y1 = pixel_y, x2 = x1 + ball_size, y2 = y1 + ball_size;
    for (int i = 0; i < page_count; i++) {
        const box_t *b = &page_boxes[i];
        if (b->x1 >= x2 || b->x2 <= x1 || b->y1 >= y2 || b->y2 <= y1) continue;
        object_t *o = &objects[page[i]];
        pick_up(o);
        touch_shape(o);
        if (is_ring(o) || o->type == BLOWER || o->type == SUCKER) touch_parts(o);
    }
    belt = push_x[BOTTOM_RIGHT] + push_x[BOTTOM] + push_x[BOTTOM_LEFT];
}

/* The most solid thing at a side, its two slanted neighbors included. */
static int most(int side)
{
    int a = touching[side], b = touching[(side + 1) % SIDES], c = touching[(side + SIDES - 1) % SIDES];
    return a > b ? a > c ? a : c : b > c ? b : c;
}
static int blocked(int side) { return most(side) >= SOLID; }

/* ---- The ball ---- */

/* 0x12df0: halves away from zero. */
static int to_pixel(double v) { return (int)(v + (v < 0.0 ? -0.5 : 0.5)); }

/* 0xf23c */
static void place_ball(void)
{
    int x = to_pixel(ball_x), y = to_pixel(ball_y);
    if (x == pixel_x && y == pixel_y) return;
    last_x = pixel_x;
    last_y = pixel_y;
    pixel_x = x;
    pixel_y = y;
}

enum { RIDE_TICKS = 8 };                          /* how often what moves takes the ball along */

static int pushed_down(void) { return push_y[BOTTOM] > 0.0 || push_y[TOP] > 0.0 || push_y[TOP_LEFT] > 0.0 || push_y[TOP_RIGHT] > 0.0; }
static int pushed_up(void) { return push_y[TOP] < 0.0 || push_y[BOTTOM] < 0.0 || push_y[BOTTOM_LEFT] < 0.0 || push_y[BOTTOM_RIGHT] < 0.0; }

/* 0x8e4c: the view keeps the ball in its middle column, and the page follows. 0x1b1c: up and down only the page changes, once the
 * ball leaves it. */
static void scroll(void)
{
    int x = page_x, y = page_y;
    view_x = middle(pixel_x, ball_size) - page_x - VIEW_W / 2;
    if (view_x < 0) { x -= VIEW_W; view_x = VIEW_W - 1; }
    else if (view_x >= VIEW_W) { x += VIEW_W; view_x = 0; }
    double down = speed_y + (dying ? 0.0 : (double)(pushed_down() - pushed_up()) / RIDE_TICKS);
    if (pixel_y < page_y && down < 0.0) y -= PAGE_STEP;
    if (pixel_y + ball_size > page_y + VIEW_H && down > 0.0) y += PAGE_STEP;
    if (x != page_x || y != page_y) open_page(x, y);
}

/* 0x8d8 */
static void move_ball(double dx, double dy)
{
    ball_x += dx;
    ball_y += dy;
    place_ball();
    scroll();
    look_around();
}

/* 0xd80: the rest of the tick still runs. */
static void die(void)
{
    if (ball_state != IS_SMALL) {
        ball_x = ball_x + ball_size / 2.0 - SMALL / 2;
        ball_y = ball_y + ball_size / 2.0 - SMALL / 2;
        growing = 0;
        set_size(SMALL);
        place_ball();
    }
    ball_state = IS_CHANGING;
    dying = DEATH_TICKS;
    power = NO_POWER;
    power_left = 0;
    play(SOUND_DEATH);
}

/* 0xea4 */
static void spawn(void)
{
    ball_state = spawn_big ? IS_BIG : IS_SMALL;
    set_size(spawn_big ? BIG : SMALL);
    growing = dying = keys_tapped = 0;
    ball_x = spawn_x - ball_size / 2;
    ball_y = spawn_y - ball_size / 2;
    move_ball(0.0, 0.0);
    speed_x = speed_y = 0.0;
    /* 0x8f34 */
    int y = (int)(ball_y + ball_size / 2.0);
    open_page((int)(ball_x + ball_size / 2.0) - VIEW_W, (y < 0 ? y - PAGE_STEP : y) / PAGE_STEP * PAGE_STEP);
    view_x = VIEW_W / 2;
}

/* 0xb28: the ball grows and waits. Without a life left, lives is -1 and the game is over. */
static void lose_life(void)
{
    enum { GROWS = 2 };
    if (ball_size + GROWS > BIG) ball_state = IS_BIG;
    else {
        set_size(ball_size + GROWS);
        move_ball(-GROWS / 2, -GROWS / 2);
    }
    if (--dying) return;
    frame = 0;
    if (--lives >= 0) spawn();
}

/* 0x17f8 */
static void handle_event(void)
{
    if (event == BIGGER && ball_state == IS_SMALL) {
        growing = 1;
        ball_state = IS_CHANGING;
        play(SOUND_BIGGER);
    } else if (event == SMALLER && ball_state == IS_BIG) {
        growing = -1;
        ball_state = IS_CHANGING;
        play(SOUND_SMALLER);
    } else if (event == INVERSE || event == HACCEL || event == VACCEL) {
        if (!power_touched) play(SOUND_POWER);
        power = event == INVERSE ? POWER_INVERSE : event == HACCEL ? POWER_SPEED : POWER_JUMP;
        power_left = POWER_TICKS;
    } else if (is_spike(event) && !unhurt) {
        die();
    }
    power_touched = event != 0;
}

/* 0x19ac: a pixel larger, after making room for it. Without room the ball bursts. */
static void grow(void)
{
    if (blocked(LEFT) && blocked(RIGHT)) { die(); look_around(); return; }
    int right = blocked(LEFT) || (!blocked(RIGHT) && ball_size % 2);
    int top = blocked(TOP), bottom = blocked(BOTTOM);
    move_ball(right ? 1.0 : -1.0, 0.0);
    top |= blocked(TOP);
    bottom |= blocked(BOTTOM);
    if (right) move_ball(-1.0, 0.0);
    if (top && bottom) { die(); look_around(); return; }
    if (bottom || (!top && ball_size % 2)) move_ball(0.0, -1.0);
    set_size(ball_size + 1);
    look_around();
    if (ball_size == BIG) { ball_state = IS_BIG; growing = 0; }
}

/* 0x1940 */
static void shrink(void)
{
    set_size(ball_size - 1);
    move_ball(0.5, 0.5);
    if (ball_size == SMALL) { ball_state = IS_SMALL; growing = 0; }
}

/* 0x1da4: what moves takes the ball along by a pixel, or crushes it. */
static void push_or_crush(int blocked_side, double dx, double dy)
{
    if (blocked(blocked_side)) die();
    else move_ball(dx, dy);
}

static void ride(void)
{
    if (push_y[BOTTOM] > 0.0) move_ball(0.0, 1.0);
    if (push_y[TOP] < 0.0) move_ball(0.0, -1.0);
    if (push_y[BOTTOM] < 0.0 || push_y[BOTTOM_LEFT] < 0.0 || push_y[BOTTOM_RIGHT] < 0.0) push_or_crush(TOP, 0.0, -1.0);
    if (push_y[TOP] > 0.0 || push_y[TOP_LEFT] > 0.0 || push_y[TOP_RIGHT] > 0.0) push_or_crush(BOTTOM, 0.0, 1.0);
    if (push_x[LEFT] > 0.0 || push_x[BOTTOM_LEFT] > 0.0 || push_x[TOP_LEFT] > 0.0) push_or_crush(RIGHT, 1.0, 0.0);
    if (push_x[RIGHT] < 0.0 || push_x[TOP_RIGHT] < 0.0 || push_x[BOTTOM_RIGHT] < 0.0) push_or_crush(LEFT, -1.0, 0.0);
}

/* ---- Forces ---- */

typedef struct {
    double drag_x, drag_y;          /* what slows it against the ground, and against the air */
    double gravity_x, gravity_y;
    double jump;                    /* a jump's speed; off rubber, what it adds to the square of the speed */
    double top_speed, roll;         /* how fast the keys make it, and how soon */
    double soft;                    /* the square of the hardest hit that doesn't bounce back */
    double spring, spring_rubber;   /* how much of a hit comes back */
} forces_t;

/* Resources 18 to 21 of bounce.r01 through 0x2464: small and big, in the air and then in water. The file has gravity and drag as
 * parts of GRAVITY and the rest in blocks of 12 pixels, and the jump as its height in half blocks: its speed is sqrt(24 * height *
 * GRAVITY). */
#define GRAVITY 0.008496                          /* pixels a tick, each tick */
#define BLOCK 12.0
#define JUMP_5 1.0097128304622063
#define JUMP_8 1.2771969307824067
static const forces_t natural[2][2] = {
    {{.drag_x = GRAVITY, .gravity_y = GRAVITY, .jump = JUMP_5, .top_speed = BLOCK * 0.06, .roll = BLOCK * 0.002664,
      .soft = BLOCK * 0.008, .spring = 0.6, .spring_rubber = 0.9},
     {.drag_x = GRAVITY, .gravity_y = GRAVITY, .jump = JUMP_8, .top_speed = BLOCK * 0.08, .roll = BLOCK * 0.002664,
      .soft = BLOCK * 0.008, .spring = 0.6, .spring_rubber = 0.9}},
    {{.drag_x = GRAVITY * 1.5649717514124293, .drag_y = GRAVITY * 0.56497175141242939, .gravity_y = GRAVITY, .jump = JUMP_5,
      .top_speed = BLOCK * 0.048, .roll = BLOCK * 0.002664, .spring = 1.0, .spring_rubber = 1.0},
     {.drag_x = GRAVITY * 1.5649717514124293, .drag_y = GRAVITY * 0.56497175141242939, .gravity_y = GRAVITY * -0.7344632768361582,
      .jump = JUMP_8, .top_speed = BLOCK * 0.04, .roll = BLOCK * 0.002664, .spring = 1.0, .spring_rubber = 1.0}}};

/* 0x910 */
static forces_t forces_now(void)
{
    const forces_t *a = &natural[in_water][0], *b = &natural[in_water][1];
    forces_t f = ball_state == IS_BIG ? *b : *a;
    if (ball_state == IS_CHANGING) {
        double big = (ball_size - SMALL) / (double)BIG, small = 1.0 - big;
#define MIX(field) f.field = a->field * small + b->field * big
        MIX(drag_x); MIX(drag_y); MIX(gravity_x); MIX(gravity_y); MIX(jump); MIX(top_speed); MIX(roll); MIX(soft); MIX(spring); MIX(spring_rubber);
#undef MIX
    }
    if (power == POWER_INVERSE) { f.gravity_x = -f.gravity_x; f.gravity_y = -f.gravity_y; }
    if (power == POWER_SPEED) { f.top_speed *= 2.0; f.roll *= 2.0; }
    if (power == POWER_JUMP) f.jump *= 2.0;
    if (in_wind) {
        f.gravity_x = ball_state == IS_BIG ? wind_x / 2.0 : wind_x;
        f.gravity_y = ball_state == IS_BIG ? wind_y / 2.0 : wind_y;
        f.drag_x = f.drag_y = 0.0;
    }
    return f;
}

static double size_of(double v) { return v < 0.0 ? -v : v; }

typedef struct {
    double x, y;
} vector_t;

/* Whether (x, y) goes into something solid at that side. */
static int goes_into(int side, double x, double y)
{
    static const signed char to_x[SIDES] = {0, 1, 1, 1, 0, -1, -1, -1}, to_y[SIDES] = {-1, -1, 0, 1, 1, 1, 0, -1};
    return touching[side] >= SOLID && to_x[side] * x + to_y[side] * y > 0.0;
}

static int goes_into_any(double x, double y)
{
    for (int side = 0; side < SIDES; side++) if (goes_into(side, x, y)) return 1;
    return 0;
}

/* The part of (x, y) along a side's surface. The rest goes into it. */
static vector_t along(int side, double x, double y)
{
    if (side == TOP || side == BOTTOM) return (vector_t){x, 0.0};
    if (side == LEFT || side == RIGHT) return (vector_t){0.0, y};
    if (side == TOP_LEFT || side == BOTTOM_RIGHT) return (vector_t){(x - y) / 2.0, (y - x) / 2.0};
    return (vector_t){(x + y) / 2.0, (x + y) / 2.0};
}

static const unsigned char side_order[SIDES] = {TOP, LEFT, RIGHT, BOTTOM, BOTTOM_RIGHT, TOP_LEFT, TOP_RIGHT, BOTTOM_LEFT};

static void bounce_sound(void)
{
    if (!in_water) play(ball_state == IS_SMALL ? SOUND_BOUNCE : SOUND_BIG_BOUNCE);
}

/* 0x1574, 0x14e8: each side turns back part of what goes into it. */
static void bounce_off(const forces_t *f)
{
    for (int i = 0; i < SIDES; i++) {
        int side = side_order[i];
        if (!goes_into(side, speed_x, speed_y)) continue;
        vector_t keep = along(side, speed_x, speed_y);
        vector_t hit = along((side + 2) % SIDES, speed_x, speed_y);   /* across: the rest of it */
        double spring = touching[side] == BOUNCY ? f->spring_rubber : f->spring;
        double back_x = hit.x * spring, back_y = hit.y * spring;
        speed_x = keep.x;
        speed_y = keep.y;
        if (back_x * back_x + back_y * back_y < f->soft) continue;
        speed_x -= back_x;
        speed_y -= back_y;
        bounce_sound();
    }
    if (goes_into_any(speed_x, speed_y)) speed_x = speed_y = 0.0;
}

enum { JUMP_WAITS = 10 };                         /* a key let go still counts for so long */

/* 0x15e4: off the ground, or off the ceiling while gravity is turned around. */
static void jump(const forces_t *f)
{
    since_jump = (keys_held | keys_tapped) & KEY_JUMP ? 0 : since_jump + 1;
    int ground = power == POWER_INVERSE ? TOP : BOTTOM, ceiling = power == POWER_INVERSE ? BOTTOM : TOP;
    int thrown = unhurt && is_spike(event);
    if ((since_jump > JUMP_WAITS && !thrown) || !blocked(ground) || blocked(ceiling)) return;
    double up = power == POWER_INVERSE ? 1.0 : -1.0;
    if (most(ground) == BOUNCY) speed_y = up * __builtin_sqrt(speed_y * speed_y + f->jump);
    else if (size_of(speed_y) < f->jump) speed_y = up * f->jump;
    bounce_sound();
}

/* 0xe574: toward a stop by at most `by`. */
static double slow(double speed, double by)
{
    if (speed > 0.0) return -(speed < by ? speed : by);
    if (speed < 0.0) return -speed < by ? -speed : by;
    return 0.0;
}

/* 0xe5fc: the same, for a speed on the side of its target that `by` leads away from. */
static double steer(double over, double by)
{
    if (over > 0.0 && by < 0.0) return -(over < -by ? over : -by);
    if (over < 0.0 && by > 0.0) return -over < by ? -over : by;
    return 0.0;
}

/* 0xfc0, 0x1148: gravity, drag and the keys, for a part of a tick. */
static void push_ball(const forces_t *f, double part)
{
    int keys = (keys_held | keys_tapped) & (KEY_LEFT | KEY_RIGHT);
    double to = keys == KEY_RIGHT ? 1.0 : keys == KEY_LEFT ? -1.0 : 0.0;
    double over_ground = speed_x - belt;
    const double least = 1e-10, grip = 100.0;     /* a belt takes the ball along at once (0xf4c) */
    int new_belt = belt != 0.0 && size_of(belt - belt_before) >= least;
    belt_before = belt;
    double x = f->gravity_x * part, y = f->gravity_y * part;
    x += slow(over_ground + x, f->drag_x * part);
    y += slow(speed_y + y, f->drag_y * part);
    if (new_belt) {
        x += slow(over_ground + x, f->drag_x * grip);
        y += slow(speed_y + y, f->drag_y * grip);
    }
    x += steer(over_ground + x - to * f->top_speed, to * f->roll * part);
    for (int i = 0; i < SIDES; i++) {
        int side = side_order[i];
        if (!goes_into(side, x, y)) continue;
        vector_t v = along(side, x, y);
        double all = side % 2 ? 2.0 : 1.0;
        x = all * v.x;
        y = all * v.y;
    }
    if (goes_into_any(x, y)) return;
    speed_x += x;
    speed_y += y;
}

/* ---- The game ---- */

/* 0xb60: in steps of a pixel at most. */
static void tick_ball(void)
{
    double left = 1.0;
    do {
        double way = size_of(speed_x * left) + size_of(speed_y * left);
        int steps = (int)way;
        if (steps < way || !steps) steps++;
        double part = left / steps;
        move_ball(speed_x * left / steps, speed_y * left / steps);
        left -= part;
        handle_event();
        if (frame % FRAME_TICKS == 0) {
            if (growing > 0) grow();
            else if (growing < 0) shrink();
        }
        forces_t f = forces_now();
        bounce_off(&f);
        jump(&f);
        push_ball(&f, part);
    } while (left > 0.0);
    keys_tapped = 0;
}

/* 0x8214. After it, level_done or lives < 0 ends the level. */
static void tick(void)
{
    if (power_left && !--power_left) power = NO_POWER;
    clock++;
    frame++;
    if (frame % RIDE_TICKS == 0 && !dying) ride();
    move_objects();
    if (dying) lose_life();
    else tick_ball();
}

/* ---- Levels ---- */

static int read_bytes(const unsigned char **from, int count)
{
    unsigned v = 0;
    for (int i = 0; i < count; i++) v |= (unsigned)*(*from)++ << 8 * i;
    return count == 2 ? (short)v : (int)v;
}

static object_t read_object(const unsigned char **from)
{
    /* What each type measures, pointing up or down. The others have it in the file. */
    static const unsigned char sizes[][2] = {
        [RING] = {24, 16}, [MOVING_SPIKE] = {16, 16}, [SPIKE] = {8, 16}, [BIGGER] = {8, 20}, [SMALLER] = {16, 12}, [EXIT] = {16, EXIT_H},
        [PLATFORM] = {24, 8}, [SUCKER] = {60, 120}, [BLOWER] = {40, 75}, [BONUS] = {16, 16}, [INVERSE] = {16, 16}, [HACCEL] = {16, 16},
        [VACCEL] = {16, 16}, [BIG_RING] = {34, 13}};
#define SHORT() ((short)read_bytes(from, 2))
    object_t o = {.type = (unsigned char)read_bytes(from, 1)};
    if (moves(&o)) {                              /* 0xec50. x, y: where it is until its page opens. */
        o.home_y = SHORT(); o.home_x = SHORT();
        o.step_y = SHORT(); o.step_x = SHORT();
        o.length = SHORT();
        o.x = SHORT(); o.y = SHORT();
        o.phase = SHORT();
    } else {
        int filled = o.type == BRICK || o.type == WATER || o.type == RUBBER;
        if (!filled && !is_slope(&o) && o.type != EXIT) o.variant = (unsigned char)read_bytes(from, 1);
        o.x = SHORT(); o.y = SHORT();
        if (filled) {
            o.w = (short)(SHORT() - o.x);
            o.h = (short)(SHORT() - o.y);
            return o;
        }
        if (is_slope(&o)) {
            o.w = o.h = SHORT();
            o.variant = (unsigned char)read_bytes(from, 1);
            return o;
        }
        if (o.type == CONVEYOR) {
            o.w = SHORT();
            o.h = CONVEYOR_H;
            return o;
        }
    }
#undef SHORT
    int turned = o.type != BONUS && o.variant & 1;
    o.w = sizes[o.type][turned];
    o.h = sizes[o.type][!turned];
    return o;
}

/* 0x97fc. The caller sets lives and score. */
static void load_level(const unsigned char *file)
{
    enum { FILE_ID = 9, NAME_ID = 9, UNUSED = 2 };
    file += FILE_ID;
    file += 1 + 2 * file[0] + NAME_ID;            /* the level's name, in UTF-16 */
    int x = read_bytes(&file, 4), y = read_bytes(&file, 4);
    spawn_big = read_bytes(&file, 1);
    object_count = read_bytes(&file, 2);
    file += UNUSED;
    rings_left = 0;
    for (int i = 0; i < object_count; i++) {
        objects[i] = read_object(&file);
        boxes[i] = box_of(&objects[i]);
        if (!i || boxes[i].y1 < level_top) level_top = boxes[i].y1;
        if (!i || boxes[i].y2 > level_bottom) level_bottom = boxes[i].y2;
        rings_left += is_ring(&objects[i]);
    }
    int half = (spawn_big ? BIG : SMALL) / 2;
    spawn_x = x + half;
    spawn_y = y + half;
    checkpoint = 0;
    clock = frame = spike_turn = level_done = keys_held = 0;
    exit_open = belt = belt_before = speed_x = speed_y = 0.0;
    since_jump = JUMP_WAITS + 1;
    power = NO_POWER;
    power_left = power_touched = unhurt = 0;
    sound = NO_SOUND;
    for (int side = 0; side < SIDES; side++) push_y[side] = 0.0;
    page_x = page_y = page_count = 0;
    spawn();
}

/* ---- A game to be continued ---- */

/* An unfinished level. What moves isn't here: its place follows from the ticks. */
typedef struct {
    double ball_x, ball_y, speed_x, speed_y, exit_open, belt;
    uint32_t taken[3];                            /* a bit for each ring and bonus, in the level's order */
    int32_t frame, page_opened, spike_turn, score, spawn_x, spawn_y;
    int16_t checkpoint, page_x, page_y, last_x, last_y, power_left, dying;
    int8_t lives, ball_size, ball_state, growing, since_jump, spawn_big, power, power_touched, unhurt, unused[5];
} game_t;

static int can_take(const object_t *o) { return is_ring(o) || o->type == BONUS; }

static game_t store_game(void)
{
    game_t g = {.ball_x = ball_x, .ball_y = ball_y, .speed_x = speed_x, .speed_y = speed_y, .exit_open = exit_open, .belt = belt_before,
                .frame = frame, .page_opened = page_opened, .spike_turn = spike_turn, .score = score, .spawn_x = spawn_x, .spawn_y = spawn_y,
                .checkpoint = (int16_t)(checkpoint ? checkpoint - objects : -1), .page_x = (int16_t)page_x, .page_y = (int16_t)page_y,
                .last_x = (int16_t)last_x, .last_y = (int16_t)last_y, .power_left = (int16_t)power_left, .dying = (int16_t)dying,
                .lives = (int8_t)lives, .ball_size = (int8_t)ball_size, .ball_state = (int8_t)ball_state, .growing = (int8_t)growing,
                .since_jump = (int8_t)(since_jump > JUMP_WAITS ? JUMP_WAITS + 1 : since_jump), .spawn_big = (int8_t)spawn_big,
                .power = (int8_t)power, .power_touched = (int8_t)power_touched, .unhurt = (int8_t)unhurt};
    for (int i = 0, n = 0; i < object_count; i++) {
        if (can_take(&objects[i])) g.taken[n / 32] |= (uint32_t)objects[i].gone << n % 32, n++;
    }
    return g;
}

/* NaN isn't within anything. */
static int within(double v, double least, double most_of_all) { return v >= least && v <= most_of_all; }

/* Whether it could be a game at all, and nothing in it leads out of a table. */
static int is_game(const game_t *g)
{
    const double far = 32767.0, fast = 100.0;
    int size_fits = g->ball_state == IS_SMALL ? g->ball_size == SMALL : g->ball_state == IS_BIG ? g->ball_size == BIG : g->ball_state == IS_CHANGING;
    int grows_well = !g->growing || (g->ball_state == IS_CHANGING && !g->dying && within(g->growing, -1, 1) &&
                                     within(g->ball_size, g->growing < 0 ? SMALL + 1 : SMALL, g->growing > 0 ? BIG - 1 : BIG));
    return within(g->ball_x, -far, far) && within(g->ball_y, -far, far) && within(g->speed_x, -fast, fast) && within(g->speed_y, -fast, fast) &&
           within(g->exit_open, 0, EXIT_H - 1) && within(g->belt, -fast, fast) && within(g->ball_size, SMALL, BIG) && size_fits && grows_well &&
           within(g->frame, 0, INT32_MAX / 2) && within(g->page_opened, 0, g->frame) && within(g->spike_turn, 0, INT32_MAX / 2) &&
           within(g->spawn_x, -far, far) && within(g->spawn_y, -far, far) && within(g->checkpoint, -1, MAX_OBJECTS - 1) &&
           within(g->power, NO_POWER, POWER_JUMP) && within(g->power_left, 0, POWER_TICKS) && within(g->dying, 0, DEATH_TICKS);
}

/* Spikes move in turns (move_objects()), so each is where its last turn on this page left it. */
static void restore_spikes(void)
{
    int movers = 0, nth = 0, now = frame;
    for (int i = 0; i < page_count; i++) movers += moves(&objects[page[i]]);
    int turns = (movers + 1) / 2;
    for (int i = 0; i < page_count; i++) {
        object_t *o = &objects[page[i]];
        if (!moves(o)) continue;
        int turns_ago = (spike_turn - nth++ / 2 % turns + turns) % turns;
        int moved = now - now % FRAME_TICKS - turns_ago * FRAME_TICKS;
        if (o->type != MOVING_SPIKE) continue;
        frame = moved > page_opened ? moved : page_opened;
        move_object(o);
    }
    frame = now;
}

/* After load_level(), for a game that is_game(). */
static void restore_game(const game_t *g)
{
    enum { LONG_AGO = -60 * TICK_HZ };
    for (int i = 0, n = 0; i < object_count; i++) {
        object_t *o = &objects[i];
        if (!can_take(o)) continue;
        o->gone = g->taken[n / 32] >> n % 32 & 1;
        o->gone_at = LONG_AGO;
        rings_left -= is_ring(o) && o->gone;
        n++;
    }
    frame = g->frame;
    score = g->score;
    lives = g->lives;
    checkpoint = g->checkpoint >= 0 && g->checkpoint < object_count ? &objects[g->checkpoint] : 0;
    spawn_x = g->spawn_x;
    spawn_y = g->spawn_y;
    spawn_big = g->spawn_big;
    speed_x = g->speed_x;
    speed_y = g->speed_y;
    ball_state = g->ball_state;
    growing = g->growing;
    dying = g->dying;
    since_jump = g->since_jump;
    power = g->power;
    power_left = g->power_left;
    power_touched = g->power_touched;
    unhurt = g->unhurt;
    belt_before = g->belt;
    set_size(g->ball_size);

    open_page(g->page_x, g->page_y);
    page_opened = g->page_opened;
    spike_turn = g->spike_turn;
    restore_spikes();
    exit_open = g->exit_open;
    for (int i = 0; i < object_count; i++) if (objects[i].type == EXIT) show_door(&objects[i]);

    ball_x = g->ball_x;
    ball_y = g->ball_y;
    pixel_x = to_pixel(ball_x);
    pixel_y = to_pixel(ball_y);
    last_x = g->last_x;
    last_y = g->last_y;
    view_x = middle(pixel_x, ball_size) - page_x - VIEW_W / 2;
    if (!within(view_x, 0, VIEW_W - 1)) view_x = VIEW_W / 2;   /* only if the page isn't the ball's: scroll() finds it */
    look_around();                                /* what it touches there was taken before */
}
