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

enum { MOST_WIDGETS = 8, LOAD_OP = 7, SCREEN = 480 };
static struct { int type, width, height; } widgets[MOST_WIDGETS];
static int widget_count, frame_rate, exited, plays, stops, now_ms;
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
int32_t sys_info(int32_t k) { return k == INFO_SCREEN_WIDTH || k == INFO_SCREEN_HEIGHT ? SCREEN : 115; }
int32_t sys_millis(void) { return now_ms; }
int32_t sys_frame_rate(int32_t fps) { frame_rate = fps; return 0; }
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
static void run(int ms)
{
    while (ms > 0 && frame_rate) {
        int frame_ms = 1000 / frame_rate;
        ms -= frame_ms;
        now_ms += frame_ms;
        on_frame(now_ms);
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
    picture_of("menu-how-to");
    assert(screen == HELP);
    button(BUTTON_PRIMARY);
    assert(screen == PLAYING && level == 0 && lives == FIRST_LIVES && frame_rate);
}

static void rolling_and_jumping(void)
{
    double x = ball_x;                              /* a finger at the right, which then slides up */
    run(300);
    on_event(EV_TOUCH_DOWN, 470, 300);
    run(1000);
    assert(ball_x > x + 5 && keys_held == KEY_RIGHT);
    on_event(EV_GESTURE, GESTURE_RIGHT, 0);
    assert(screen == PLAYING);
    on_event(EV_TOUCH_MOVE, 470, 240);
    assert(keys_held == KEY_RIGHT && keys_tapped & KEY_JUMP);
    run(100);
    on_event(EV_TOUCH_MOVE, 470, 230);              /* one slide is one jump */
    assert(keys_held == KEY_RIGHT && !keys_tapped);
    on_event(EV_TOUCH_UP, 470, 230);
    assert(!keys_held);
    on_event(EV_TOUCH_DOWN, 240, 300);              /* the middle jumps until the finger leaves it */
    assert(keys_held == KEY_JUMP);
    on_event(EV_TOUCH_MOVE, 100, 300);
    assert(keys_held == KEY_LEFT);
    on_event(EV_TOUCH_MOVE, 240, 300);              /* and going through it doesn't jump */
    assert(!keys_held);
    on_event(EV_TOUCH_UP, 240, 300);
    run(3000);
    double ground = ball_y, highest = ball_y;       /* the button, too short for a frame to see */
    button(BUTTON_PRIMARY);
    for (int i = 0; i < 40; i++) { run(50); if (ball_y < highest) highest = ball_y; }
    assert(highest < ground - 20);
}

static void pausing(void)
{
    double x = ball_x;
    button(BUTTON_SECONDARY);
    assert(screen == PAUSED && !frame_rate && flash.unfinished);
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
    assert(screen == MESSAGE && !flash.unfinished && flash.level == 1 && flash.game.score == score);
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
    flash.reached = 8;
    open_app();
    choose(OPEN_LEVELS);
    picture_of("menu-levels");
    tap(300, 400);                                  /* a level not reached yet */
    assert(screen == LEVEL_LIST && !has(FIRST_LEVEL + 9));
    flash.reached = LEVELS - 1;
    open_app();
    choose(OPEN_LEVELS);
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
    rolling_and_jumping();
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
