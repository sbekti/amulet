/* Sampler with 41 pads (sampler_many.h): those that scroll away become the next to come. */
#undef NDEBUG
#define main sampler_main
#include "sampler_app_harness.c"
#undef main

enum { PADS = 41, ROW = 136, TOP = 108 };

/* Every pad on the screen is there and in its place, the one in the first place being `first`. */
static void whole(int first)
{
    int scrolled = lv_obj_get_scroll_y(lv_obj_get_child(s_root, 0));
    for (int place = 0; place < PADS; place++) {
        int top = TOP + place / 2 * ROW - scrolled;
        if (top < 0 || top + ROW > SIZE) continue;
        int pad = first == 1 ? place + 1 : place ? place : PADS;
        char selector[20];
        int x, y;
        snprintf(selector, sizeof(selector), "text=Pad %d", pad);
        if (!muse_ui_query_point(selector, &x, &y) || y < top || y > top + ROW || (x > SIZE / 2) != place % 2) {
            fprintf(stderr, "Pad %d isn't at %d, scrolled %d\n", pad, top, scrolled);
            abort();
        }
    }
}

/* A flick of `ms`, and the whole way that the list goes on by itself. */
static void flick(int x, int from, int to, int ms, int first)
{
    s_finger = (lv_point_t){ x, from };
    s_down = true;
    run(10);
    for (int t = 10; t <= ms; t += 10) {
        s_finger.y = from + (to - from) * t / ms;
        run(10);
        whole(first);
    }
    s_down = false;
}
static void rest(int ms, int first)
{
    for (int t = 0; t < ms; t += 10) {
        run(10);
        whole(first);
    }
}
static void ends(int from, int to, int first)
{
    for (int i = 0; i < 9; i++) {
        flick(150, from, to, 50, first);
        rest(1500, first);
        assert(!s_fps);   /* nothing runs once the list rests */
    }
}

int main(void)
{
    app_open();
    assert(!s_fps);
    whole(1);
    for (int x = 150; x <= 240; x += 90) {   /* from a pad, and from between two */
        for (int i = 0; i < 9; i++) flick(x, 440, 40, 50, 1), rest(1500, 1);
        assert(shows("Pad 41") && !s_fps);
        for (int i = 0; i < 9; i++) flick(x, 40, 440, 50, 1), rest(1500, 1);
        assert(shows("Pad 1") && !s_fps);
    }
    for (int wait = 10; wait <= 400; wait += 30) {   /* a flick while the list springs back from its end, and one into a throw */
        flick(150, 100, 440, 200, 1);
        rest(wait, 1);
        flick(150, 440, 40, 70, 1);
        rest(wait, 1);
        flick(150, 440, 40, 70, 1);
        rest(1500, 1);
        assert(!s_fps);
        ends(40, 440, 1);
    }
    finger("Pad 1", 100);           /* the charm takes the touch away: no release comes */
    lv_indev_wait_release(lv_indev_get_next(NULL));
    assert(s_fps);
    run(13000);                     /* 300 frames, 40 ms each here */
    assert(!s_fps);
    let_go();
    clip_over(0);
    run(500);
    s_played = 0;
    tap("Pad 2");
    assert(s_played == 1 && !s_fps);
    int lit_color = color_by("Pad 2");
    assert(lit_color != color_by("Pad 1"));
    ends(440, 40, 1);
    assert(color_by("Pad 41") != lit_color && color_by("Pad 40") != lit_color);   /* the light stays with its pad */
    finger("Pad 41", 2300);
    let_go();
    see("Move Pad 41");
    ends(40, 440, 1);
    assert(color_by("Pad 2") == lit_color);
    tap("Pad 1");                   /* the last goes first */
    whole(PADS);
    ends(440, 40, PADS);
    s_refuse = GADGET_ERR_DENIED;   /* what one pad says, no other says in its place */
    tap("Pad 40");
    see("Muted");
    uint32_t said = s_now;
    press(150, 40, 150, 440);
    press(150, 40, 150, 440);
    assert(s_now - said < 3000 && !shows("Muted") && !shows("Pad 40"));
    view_close();
    printf("ok\n");
    return 0;
}
