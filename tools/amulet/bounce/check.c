/* Works Bounce's screens on this computer: playing, pausing, saving, the last level, and the end of the lives. compare.c checks
 * the rules, and the charm shows the rest.
 *
 *   gcc -std=gnu11 -g -fsanitize=address,undefined -DBOUNCE_DATA='"DATA_H"' tools/amulet/bounce/check.c -lm -o OUT
 *   OUT [FOLDER]     with a folder, a picture of each level's start and of a few moments goes there (.ppm)
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "../../../apps/bounce/bounce.c"

/* ---- The charm's side ---- */

enum { MOST_WIDGETS = 8, LOAD_OP = 7, SCREEN = 480, FRAME_MS = 33 };
static struct { int type, width, height; } widgets[MOST_WIDGETS];
static int widget_count, frame_rate, game_controls, exited, plays, stops, now_ms;
static saved_t flash;
static int flash_size = -1, saves;
static unsigned char shown[SCREEN_H][SCREEN_W];
static const unsigned short *shown_colors;
static int shown_w, shown_h;

int32_t ui_create(int32_t type, int32_t parent)
{
    assert(parent == UI_ROOT && widget_count + 1 < MOST_WIDGETS);
    widgets[++widget_count].type = type;
    return widget_count;
}
int32_t ui_clean(int32_t o) { assert(o == UI_ROOT); widget_count = 0; return 0; }
int32_t ui_set(int32_t o, int32_t p, int32_t v)
{
    if (p == P_WIDTH) widgets[o].width = v;
    if (p == P_HEIGHT) widgets[o].height = v;
    return 0;
}
int32_t ui_align(int32_t o, int32_t a, int32_t x, int32_t y) { (void)o, (void)a, (void)x, (void)y; return 0; }
int32_t ui_plot_levels(int32_t o, int32_t columns, const void *levels, int32_t len, const void *palette, int32_t palette_len)
{
    int rows = len / columns, top = o == bar_plot || o == menu_plot ? 0 : BAR_H;
    assert(widgets[o].type == W_PLOT && widgets[o].width == 2 * columns && widgets[o].height == 2 * rows && palette_len == COLORS * 2);
    for (int y = 0; y < rows; y++) memcpy(shown[top + y], (const char *)levels + y * columns, (size_t)columns);
    shown_w = columns;
    shown_h = top + rows;
    shown_colors = palette;
    return 0;
}
int32_t sys_info(int32_t k) { return k == INFO_SCREEN_WIDTH || k == INFO_SCREEN_HEIGHT ? SCREEN : 117; }
int32_t sys_millis(void) { return now_ms; }
int32_t sys_frame_rate(int32_t fps) { frame_rate = fps; return 0; }
void sys_game_controls(int32_t on) { game_controls = on; }
void sys_exit(void) { exited = 1; }
int32_t state_local_load(void *buf, int32_t size)
{
    if (flash_size > 0) memcpy(buf, &flash, (size_t)(flash_size < size ? flash_size : size));
    return LOAD_OP;
}
int32_t state_local_save(const void *data, int32_t size) { memcpy(&flash, data, (size_t)size); flash_size = size; saves++; return 1; }
int32_t sound_play(const void *data, int32_t len) { assert(data && len > 0 && len <= 65536); return 100 + ++plays; }
void sound_stop(void) { stops++; }

/* ---- Working it ---- */

static const char *folder;

static void picture_of(const char *name)
{
    if (!folder) return;
    char path[300];
    snprintf(path, sizeof path, "%s/%s.ppm", folder, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6 %d %d 255\n", shown_w, shown_h);
    for (int i = 0; i < shown_w * shown_h; i++) {
        unsigned p = shown_colors[shown[i / shown_w][i % shown_w]];
        fputc((int)(p >> 11) * 255 / 31, f), fputc((int)(p >> 5 & 63) * 255 / 63, f), fputc((int)(p & 31) * 255 / 31, f);
    }
    fclose(f);
}

static void tap(int x, int y)
{
    on_event(EV_TOUCH_DOWN, x, y);
    on_event(EV_TOUCH_UP, x, y);
}
static int has(int does)
{
    for (int i = 0; i < item_count; i++) if (items[i].does == does) return i + 1;
    return 0;
}
static void choose(int does)
{
    if (!has(does)) fprintf(stderr, "screen %d doesn't offer %d\n", screen, does);
    assert(screen != PLAYING && has(does));
    box_t b = items[has(does) - 1].box;
    tap(b.x1 + b.x2, b.y1 + b.y2);                  /* its middle, in pixels of the charm */
}
static void button(int which) { on_event(EV_BUTTON, which, BTN_DOWN); on_event(EV_BUTTON, which, BTN_UP); }
static int jumps;                                   /* since rest() */
static void next_frame(void)
{
    double before = speed_y;
    on_frame(now_ms);
    jumps += speed_y < -0.9 && before > speed_y + 0.5;   /* faster than it bounces by itself */
}
static void run(int ms)
{
    assert(game_controls == (screen == PLAYING));
    while (ms > 0 && frame_rate) {
        int frame_ms = 1000 / frame_rate;
        ms -= frame_ms;
        now_ms += frame_ms;
        next_frame();
    }
}
static void open_app(void)
{
    saved = (saved_t){.version = SAVED_VERSION};
    save_op = 0;
    cheats_known = exited = 0;
    on_start();
    assert(load_op && !frame_rate);
    button(BUTTON_PRIMARY);
    assert(screen == TITLE);                        /* not before what is kept is read */
    on_event(EV_DONE, LOAD_OP, flash_size < 0 ? ERR_NOT_FOUND : flash_size);
}
static void finish_level(void)
{
    rings_left = 0;
    for (int i = 0; i < object_count; i++) {
        if (objects[i].type != EXIT) continue;
        ball_x = objects[i].x;
        ball_y = objects[i].y;
        open_page(objects[i].x - VIEW_W, objects[i].y - VIEW_H / 2);
    }
    move_ball(0.0, 0.0);
    assert(level_done);
    run(100);
}

static void first_game(void)
{
    open_app();
    assert(plays == 1 && has(CONTINUE) && has(OPEN_LEVELS));
    picture_of("menu-first");
    choose(OPEN_SCORES);
    picture_of("menu-no-scores");
    button(BUTTON_SECONDARY);
    choose(OPEN_OPTIONS);
    choose(OPEN_HELP);
    picture_of("menu-help");
    assert(!has(CONTINUE));
    on_event(EV_TOUCH_DOWN, 100, 240);
    on_event(EV_GESTURE, GESTURE_RIGHT, 0);
    assert(screen == OPTIONS);
    button(BUTTON_SECONDARY);
    on_event(EV_TOUCH_DOWN, 240, 400);              /* a finger that slides off or swipes chooses nothing */
    on_event(EV_TOUCH_MOVE, 240, 100);
    on_event(EV_TOUCH_UP, 240, 400);
    on_event(EV_TOUCH_DOWN, 240, 400);
    on_event(EV_GESTURE, GESTURE_LEFT, 0);
    on_event(EV_TOUCH_UP, 240, 400);
    assert(screen == TITLE);
    choose(CONTINUE);
    assert(screen == PLAYING && level == 0 && lives == FIRST_LIVES && frame_rate);
}

/* A finger's way from one place to another, in dp and in so many ms, with the game going on. The charm reads its panel each 15 ms, and
 * later while it draws. */
static int reading_ms = 15;
static double finger_x, finger_y;
static int charm_px_of(double dp) { return (int)(dp * SCREEN / 240); }
static void lands(double x, double y) { on_event(EV_TOUCH_DOWN, charm_px(finger_x = x), charm_px(finger_y = y)); }
static void lifts(void) { on_event(EV_TOUCH_UP, charm_px(finger_x), charm_px(finger_y)); }
static void slides(double across, double up, int ms)
{
    static int drawn_ms;
    int steps = maximum(ms / reading_ms, 1);
    for (int i = 0; i < steps; i++) {
        now_ms += reading_ms;
        on_event(EV_TOUCH_MOVE, charm_px_of(finger_x += across / steps), charm_px_of(finger_y -= up / steps));
        if (now_ms - drawn_ms < FRAME_MS) continue;
        drawn_ms = now_ms;
        next_frame();
    }
}
static int rolls(void) { return controls.roll; }

/* At rest on the ground where level 1 starts, with room on both sides. */
static void rest(void)
{
    lifts();
    load_level(levels[0]);
    show_game();
    run(3000);
    assert(!speed_x && !controls.roll && !keys_tapped);
    jumps = 0;
}

/* Level 1 says how to play when it starts, until the player has done it, in both views. */
static void hinting(void)
{
    static const char *const names[2][2] = {{"hint-roll", "hint-jump"}, {"hint-roll-narrow", "hint-jump-narrow"}};
    for (int narrow = 0; narrow < 2; narrow++) {
        saved.narrow = (int8_t)narrow;
        new_game(0);
        for (int i = 0; i < HINTS; i++)
            for (int line = 0; line < 2 && hints[i].lines[line]; line++) assert(text_width(&small_font, hints[i].lines[line]) <= camera_w - 2 * EDGE);
        run(500);
        assert(hint == 0);
        picture_of(names[narrow][0]);
        lands(120, 150), slides(20, 0, 66), lifts();
        assert(hint == 1);
        button(BUTTON_SECONDARY);
        choose(RESUME);                             /* it is still there after a pause */
        run(33);
        assert(hint == 1);
        picture_of(names[narrow][1]);
        if (narrow) button(BUTTON_PRIMARY);
        else lands(120, 150), slides(0, 25, 66), lifts();
        run(33);
        assert(hint == HINTS);
        on_stop(0);                                 /* who goes on in the middle of a level knows */
        open_app();
        choose(CONTINUE);
        assert(!level && hint == HINTS);
    }
    saved.narrow = 0;
    new_game(1);
    assert(hint == HINTS);
    new_game(0);
    assert(hint == 0);
    lands(120, 200), slides(30, 40, 15), lifts();   /* both at once */
    run(33);
    assert(hint == HINTS);
}

static void steering(void)
{
    rest();                                         /* from anywhere, also from the other side */
    double x = ball_x;
    lands(200, 150);
    run(500);
    assert(!rolls() && ball_x == x);                /* a finger that rests does nothing */
    slides(-5, 0, 33);
    assert(!rolls());
    slides(-5, 0, 33);
    assert(rolls() == KEY_LEFT);
    slides(-6, 0, 33), slides(9, 0, 66);            /* and back, without lifting, from the farthest it went */
    assert(rolls() == KEY_RIGHT);
    run(1000);
    assert(rolls() == KEY_RIGHT && ball_x > x + 5); /* until it lifts */
    on_event(EV_GESTURE, GESTURE_RIGHT, 0);
    assert(screen == PLAYING);
    lifts();
    run(500);
    assert(!rolls() && !jumps);

    for (int up = -40; up <= 19; up += 59) {        /* what it did before a slide doesn't matter */
        rest();
        lands(120, 150), slides(0, up, 100), slides(12, 0, 100);
        assert(rolls() == KEY_RIGHT && !jumps);
    }

    rest();                                         /* right and left between two frames: left */
    lands(120, 150);
    on_event(EV_TOUCH_MOVE, charm_px(140), charm_px(150));
    on_event(EV_TOUCH_MOVE, charm_px(120), charm_px(150));
    x = ball_x;
    run(100);
    assert(rolls() == KEY_LEFT && ball_x < x);
}

static void flicking(void)
{
    static const int frame_times[][2] = {{33, 33}, {10, 10}, {20, 90}, {150, 40}};
    double first = 0.0;
    for (int i = 0; i < 4; i++) {
        for (int way = -1; way <= 1; way += 2) {
            rest();
            double x = ball_x;
            lands(120, 150);
            on_event(EV_TOUCH_MOVE, charm_px(120 + way * 15), charm_px(150));
            on_event(EV_TOUCH_UP, charm_px(120 + way * 30), charm_px(150));
            for (int n = 0; n < 200; n++) on_frame(now_ms += frame_times[i][n % 2]);
            double went = (ball_x - x) * way;
            if (!first) first = went;
            assert(!rolls() && went == first && went > BLOCK && went < 2 * BLOCK);
        }
    }
    for (int step = 0; step < SWIPES; step++) {     /* Swipe Distance shows how far that is */
        saved.swipe = (int8_t)(step - SWIPE_MIDDLE);
        rest();
        double x = ball_x;
        lands(120, 150);
        on_event(EV_TOUCH_UP, charm_px(150), charm_px(150));
        run(5000);
        assert(fabs((ball_x - x) / BLOCK - swipes[step].tenths / 10.0) < 0.06);
    }
    saved.swipe = 0;
    rest();                                         /* one that only the lift shows */
    lands(120, 150);
    on_event(EV_TOUCH_UP, charm_px(150), charm_px(150));
    assert(controls.roll == KEY_RIGHT && !keys_tapped);
    rest();                                         /* and a turn */
    lands(120, 150), slides(20, 0, 66);
    on_event(EV_TOUCH_UP, charm_px(130), charm_px(150));
    assert(controls.roll == KEY_LEFT && controls.push == swipes[SWIPE_MIDDLE].ticks);
    rest();                                         /* a second one the same way pushes again */
    lands(120, 150), slides(20, 0, 66), lifts();
    lands(120, 150), slides(20, 0, 66), lifts();
    assert(controls.push > swipes[SWIPE_MIDDLE].ticks / 2);
    lands(120, 150);                                /* a finger that only rests doesn't keep it going, and a tap doesn't end it */
    int left = controls.push;
    lifts();
    assert(controls.push == left && keys_tapped == KEY_JUMP);
    lands(120, 150);
    run(500);
    assert(!rolls());
}

static int jumps_after(int ms)
{
    run(ms);
    return jumps;
}

static void jumping(void)
{
    rest();
    lands(120, 150), run(66), lifts();              /* a tap */
    assert(jumps_after(500) == 1);
    rest();
    lands(120, 150), run(500), lifts();             /* too long for one */
    assert(!jumps_after(500));
    rest();
    lands(120, 100), slides(0, -30, 66), lifts();   /* down */
    assert(!jumps_after(500) && !rolls());
    rest();
    lands(120, 200), slides(5, 25, 66);             /* up, from anywhere */
    assert(jumps_after(300) == 1 && !rolls());
    run(6000);
    assert(jumps == 1);                             /* a finger that stays up there doesn't jump on */
    slides(0, -20, 66), slides(0, 25, 66);          /* down and up again is another */
    assert(jumps_after(300) == 2);
    rest();
    lands(120, 200), slides(0, 140, 2000 / 7), lifts();   /* one long swipe is one jump */
    assert(jumps_after(3000) == 1);
    rest();
    lands(120, 200), slides(0, 25, 66);
    finger_y -= 60;
    on_event(EV_TOUCH_MOVE, charm_px(finger_x), charm_px(finger_y));
    assert(!keys_tapped);                           /* also under a ceiling, where the ball is back at once */
    for (int steers = 0; steers < 2; steers++) {    /* a short one, however long the finger was there before */
        for (int waits = 0; waits <= 660; waits += 15) {
            rest();
            lands(120, 200);
            if (steers) slides(20, 0, 66);
            slides(0, 0, waits), slides(0, 23, 100);
            assert(controls.jumped);
        }
    }
    for (int waits = 200; waits <= 600; waits += 15) {   /* also after it had begun to rise, and stopped */
        rest();
        lands(120, 200), slides(0, 19, 60), slides(0, 0, waits), slides(0, 10, 15), slides(0, 11, 15);
        assert(controls.jumped);
    }
    rest();
    on_event(EV_TOUCH_DOWN, 240, 400), on_event(EV_TOUCH_UP, 240, 350);   /* one that only the lift shows */
    assert(jumps_after(300) == 1);
    rest();
    lands(120, 200), slides(0, 40, 3000), lifts();  /* a thumb that creeps up */
    assert(!jumps_after(500));
    for (int way = -1; way <= 1; way += 2) {        /* at an angle, slow and fast, it does both */
        for (int ms = FRAME_MS; ms <= 200; ms += FRAME_MS) {
            rest();
            lands(120, 200), slides(way * 40, 45, ms);
            assert(rolls() == (way < 0 ? KEY_LEFT : KEY_RIGHT) && jumps_after(100) == 1);
        }
    }
}

static void jumping_while_rolling(void)
{
    rest();
    lands(120, 200), slides(20, 0, 66);
    slides(-12, 60, 133);                           /* it drifts back, and the ball still rolls on */
    assert(rolls() == KEY_RIGHT && jumps == 1);
    slides(-12, 0, 66);                             /* a slide back right after it turns the ball */
    assert(rolls() == KEY_LEFT);
    rest();
    lands(100, 200), slides(0, 30, 100), slides(50, 15, 200);   /* up and over */
    assert(rolls() == KEY_RIGHT && jumps == 1);
    rest();
    lands(60, 200), slides(100, 0, 133), slides(0, 25, 66);   /* up, at the end of a long slide */
    assert(rolls() == KEY_RIGHT && jumps_after(100) == 1);
    rest();
    lands(100, 200), slides(60, 25, 200);           /* a thumb slides in an arc */
    assert(rolls() == KEY_RIGHT && !jumps_after(300));
    rest();
    lands(120, 200), slides(20, 0, 66);             /* the button, while a thumb rolls */
    button(BUTTON_PRIMARY);                         /* too short for a frame to see */
    assert(jumps_after(300) == 1 && rolls() == KEY_RIGHT);
    rest();
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_DOWN);  /* held, it goes on */
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_LONG);
    assert(jumps_after(6000) > 2);
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_UP);
}

/* What was down before a level stopped does nothing after it. */
static void letting_go(void)
{
    rest();
    lands(120, 150), slides(20, 0, 66);
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_DOWN);
    button(BUTTON_SECONDARY);
    assert(screen == PAUSED);
    on_event(EV_GESTURE, GESTURE_RIGHT, 0);
    on_event(EV_TOUCH_MOVE, 240, 400);
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_UP);
    assert(screen == PAUSED);
    button(BUTTON_PRIMARY);
    assert(screen == PLAYING && !controls.push && !controls.roll);
    slides(-20, 30, 66), lifts();
    assert(!rolls() && !keys_tapped);
    lands(120, 150), slides(20, 0, 66);
    level_done = 1;
    run(33);
    assert(screen == MESSAGE);
    on_event(EV_GESTURE, GESTURE_RIGHT, 0);
    lifts();
    assert(screen == MESSAGE);
    new_game(0);
    rest();
}

static void pausing(void)
{
    double x = ball_x;
    button(BUTTON_SECONDARY);
    assert(screen == PAUSED && !frame_rate && !game_controls && flash.unfinished);
    now_ms += 60000;
    picture_of("menu-pause");
    choose(RESUME);
    assert(screen == PLAYING && ball_x == x);
    on_event(EV_TOUCH_DOWN, 240, 40);               /* the bar */
    assert(screen == PAUSED);
    on_event(EV_TOUCH_UP, 240, 40);
    button(BUTTON_PRIMARY);                         /* held while the bar is touched, it doesn't resume when it is let go */
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_DOWN);
    on_event(EV_TOUCH_DOWN, 240, 40);
    on_event(EV_BUTTON, BUTTON_PRIMARY, BTN_UP);
    assert(screen == PAUSED);
    choose(OPEN_OPTIONS);
    choose(SWITCH_SOUND);
    assert(flash.quiet && stops == 1);
    choose(SWITCH_VIEW);
    picture_of("menu-options");
    assert(text_width(&medium_font, "Swipe Distance") + text_width(&medium_font, " 5") <= PANEL_W - 2 * 18);
    choose(OPEN_SWIPE);
    picture_of("menu-swipe");
    choose(SWIPE_LESS);
    assert(frame_rate && flash.swipe == -1);
    run(1000);
    assert(!frame_rate);
    choose(SWIPE_MORE);
    for (int i = 0; i < SWIPES; i++) button(BUTTON_PRIMARY);   /* it does what was chosen last */
    assert(flash.swipe == SWIPE_MIDDLE);
    picture_of("menu-swipe-farthest-start");
    run(300);
    button(BUTTON_SECONDARY);                       /* in the middle of its way */
    assert(screen == OPTIONS && !frame_rate);
    saved.swipe = 0;
    button(BUTTON_SECONDARY);
    button(BUTTON_SECONDARY);
    assert(screen == PLAYING && shown_w == VIEW_W);
    picture_of("narrow");
    on_event(EV_SCREEN, 0, 0);
    picture_of("menu-pause-narrow");
    choose(OPEN_OPTIONS);
    choose(SWITCH_SOUND);
    choose(SWITCH_VIEW);
    choose(OPEN_HELP);
    picture_of("menu-help-playing");
    button(BUTTON_SECONDARY);
    button(BUTTON_SECONDARY);
    assert(screen == PAUSED && !flash.quiet);
    button(BUTTON_SECONDARY);
    assert(screen == PLAYING && shown_w == WIDE_W);
}

static void coming_back(void)
{
    double x = ball_x, y = ball_y;                  /* the Home button closes the app in the middle of a level */
    int points = score;
    on_stop(0);
    open_app();
    choose(CONTINUE);
    assert(screen == PLAYING && ball_x == x && ball_y == y && score == points);
    button(BUTTON_SECONDARY);
    choose(OPEN_TITLE);
    assert(screen == TITLE);
    button(BUTTON_SECONDARY);
    assert(exited);
    open_app();
    choose(CONTINUE);
    assert(ball_x == x && ball_y == y);

    finish_level();
    picture_of("menu-completed");
    assert(screen == MESSAGE && !game_controls && !flash.unfinished && flash.level == 1 && flash.game.score == score);
    open_app();
    choose(CONTINUE);
    assert(screen == PLAYING && level == 1 && score > 0);
}

static void losing(void)
{
    int points = score;
    for (int left = FIRST_LIVES - 1; left >= -1; left--) {
        die();
        run(500);
        picture_of("burst");
        run(1500);
        assert(lives == left);
    }
    picture_of("menu-game-over");
    assert(screen == MESSAGE && !flash.playing && flash.scores[0] == points * SCORE_LEVELS + 1);
    button(BUTTON_PRIMARY);
    assert(screen == PLAYING && level == 1 && !score && lives == FIRST_LIVES);
    button(BUTTON_SECONDARY);
    choose(ASK_END_GAME);
    picture_of("menu-end-game");
    choose(GO_BACK);
    assert(screen == PAUSED);
    choose(ASK_END_GAME);
    choose(END_GAME);
    assert(screen == SCORE_LIST && !flash.playing);
    button(BUTTON_SECONDARY);
    assert(screen == TITLE && !saved.playing);
}

static void choosing_levels(void)
{
    flash.reached = flash.level = 0;                /* a new player can start with any of them */
    open_app();
    choose(OPEN_LEVELS);
    picture_of("menu-levels");
    choose(FIRST_LEVEL + LEVELS - 1);
    assert(screen == PLAYING && level == LEVELS - 1);
    finish_level();
    picture_of("menu-last-level");
    assert(screen == MESSAGE && !flash.playing);
    choose(OPEN_SCORES);
    open_app();
    choose(CONTINUE);
    assert(screen == PLAYING && level == 0 && !score);
    button(BUTTON_SECONDARY);
    choose(OPEN_TITLE);
    picture_of("menu-title");
    choose(OPEN_LEVELS);
    choose(FIRST_LEVEL + 2);
    picture_of("menu-start-level");
    button(BUTTON_PRIMARY);                         /* Cancel, unless something else is chosen */
    assert(screen == LEVEL_LIST);
    choose(FIRST_LEVEL + 2);
    choose(FIRST_LEVEL + 2);
    assert(screen == PLAYING && level == 2);
}

static void cheat_with(int which)
{
    button(BUTTON_SECONDARY);
    choose(OPEN_CHEATS);
    choose(FIRST_CHEAT + which);
    assert(screen == PLAYING);
}

static void cheating(void)
{
    open_app();
    for (int i = 0; i < 5; i++) tap(240, 100);
    choose(CONTINUE);
    cheat_with(CHEAT_UNHURT);
    assert(unhurt);
    button(BUTTON_SECONDARY);
    choose(OPEN_CHEATS);
    picture_of("menu-cheats");
    button(BUTTON_SECONDARY);
    button(BUTTON_SECONDARY);
    cheat_with(CHEAT_BIGGER);
    run(1000);
    assert(ball_state == IS_BIG);
    cheat_with(CHEAT_END);
    run(100);
    assert(screen == MESSAGE);
}

static void high_scores(void)
{
    memset(saved.scores, 0, sizeof saved.scores);
    for (int i = 1; i <= SCORES + 3; i++) add_high_score(i * 7 % 13 * 100, i);
    for (int i = 1; i < SCORES; i++) assert(saved.scores[i - 1] > saved.scores[i] && saved.scores[i]);
    assert(saved.scores[0] / SCORE_LEVELS == 1200);
    open_menu(SCORE_LIST);
    picture_of("menu-scores");
}

static int next_keys(unsigned *seed) { return (int)((*seed = *seed * 1103515245u + 12345u) >> 16) % 8; }

/* A level put away and taken out again goes on as if nothing had happened. */
static void keeping(void)
{
    enum { TICKS = 6000, EVERY = 487, AFTER = 300, KEYS_FOR = 40 };
    static double trace[AFTER][4];
    for (int i = 0; i < LEVELS; i++) {
        lives = FIRST_LIVES;
        score = 0;
        load_level(levels[i]);
        int collectible = 0;
        for (int o = 0; o < object_count; o++) collectible += can_take(&objects[o]);
        assert(collectible <= (int)sizeof saved.game.taken * 8);
        unsigned seed = (unsigned)i + 1;
        for (int t = 0; t < TICKS && lives >= 0 && !level_done; t++) {
            if (t % KEYS_FOR == 0) keys_held = next_keys(&seed);
            if (t == TICKS / 2) for (int o = 0; o < object_count; o++) if (is_ring(&objects[o])) objects[o].gone = 1, rings_left = 0;
            tick();
            if (t % EVERY || lives < 0 || level_done) continue;
            game_t kept = store_game();
            unsigned seed_then = seed;
            int held = keys_held, ticks = 0;
            assert(is_game(&kept));
            for (; ticks < AFTER && lives >= 0 && !level_done; ticks++) {
                if (ticks % KEYS_FOR == 0) keys_held = next_keys(&seed);
                tick();
                memcpy(trace[ticks], (double[]){ball_x, ball_y, speed_x, speed_y}, sizeof *trace);
            }
            int points = score, left = lives;
            load_level(levels[i]);
            restore_game(&kept);
            game_t again = store_game();
            assert(!memcmp(&kept, &again, sizeof kept) && sound == NO_SOUND);
            seed = seed_then;
            for (int k = 0; k < ticks; k++) {
                if (k % KEYS_FOR == 0) keys_held = next_keys(&seed);
                tick();
                if (memcmp(trace[k], (double[]){ball_x, ball_y, speed_x, speed_y}, sizeof *trace)) fprintf(stderr, "level %d tick %d + %d\n", i + 1, t, k);
                assert(!memcmp(trace[k], (double[]){ball_x, ball_y, speed_x, speed_y}, sizeof *trace));
            }
            assert(points == score && left == lives);
            load_level(levels[i]);
            restore_game(&kept);
            seed = seed_then;
            keys_held = held;
        }
    }
}

/* Whatever the flash holds, nothing goes wrong. */
static void damaged(void)
{
    unsigned seed = 1;
    new_game(17);
    run(500);
    keep_game();
    saved_t good = saved;
    for (int i = 0; i < 20000; i++) {
        flash = good;
        for (int n = 0; n < 1 + i % 3; n++) {
            seed = seed * 1103515245u + 12345u;
            ((unsigned char *)&flash)[(seed >> 8) % sizeof flash] = (unsigned char)(seed >> 24);
        }
        if (!is_valid(&flash, sizeof flash)) continue;
        saved = flash;
        if (!saved.playing) continue;
        continue_game();
        run(300);
    }
}

/* A page next to the last one is drawn only in part. It has to look as if all of it was. */
static void paging(void)
{
    static unsigned char at_once[sizeof scene_pixels];
    for (int i = 0; i < LEVELS; i++) {
        new_game(i);
        for (int step = 0; step < 12; step++) {
            open_page(page_x + (step < 8 ? VIEW_W : -VIEW_W), page_y);
            draw_scene();
            int live = scene.live_count, over = scene.over_count;
            memcpy(at_once, scene_pixels, sizeof scene_pixels);
            scene.drawn = 0;
            draw_scene();
            assert(!memcmp(at_once, scene_pixels, sizeof scene_pixels) && live == scene.live_count && over == scene.over_count);
        }
    }
}

/* Every picture that a level can show. */
static void looking(void)
{
    for (int i = 0; i < LEVELS; i++) {
        char name[40];
        new_game(i);
        run(100);
        snprintf(name, sizeof name, "level%02d", i + 1);
        picture_of(name);
        for (int o = 0; o < object_count; o++) {
            for (int gone = 0; gone < 2; gone++) {
                object_t kept = objects[o];
                if (can_take(&kept)) objects[o].gone = (unsigned char)gone;
                open_page(kept.x + kept.w / 2 - VIEW_W, kept.y - VIEW_H / 2);
                pixel_x = kept.x;
                pixel_y = kept.y;
                clock += 7;
                scene.drawn = 0;
                draw_game();
                snprintf(name, sizeof name, "type%02d-%d-%d", kept.type, kept.variant, gone);
                picture_of(name);
                objects[o] = kept;
            }
        }
    }
}

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : 0;
    first_game();
    hinting();
    for (int i = 0; i < 2; i++, reading_ms = FRAME_MS) {
        steering();
        flicking();
        jumping();
        jumping_while_rolling();
    }
    letting_go();
    pausing();
    coming_back();
    losing();
    choosing_levels();
    cheating();
    high_scores();
    keeping();
    damaged();
    paging();
    looking();
    flash.game.lives = MAX_LIVES + 1;               /* what can't be is not used */
    open_app();
    assert(!saved.playing);
    puts("OK");
}
