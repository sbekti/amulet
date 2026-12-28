/* Sampler with 41 pads (sampler_many.h): those that scroll away become the next to come. */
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
    for (int t = 0; t < 1500; t += 10) {
        run(10);
        whole(first);
    }
    assert(!s_fps);   /* nothing runs once the list rests */
}

int main(void)
{
    app_open();
    assert(!s_fps);
    whole(1);
    for (int x = 150; x <= 240; x += 90) {   /* from a pad, and from between two */
        for (int i = 0; i < 9; i++) flick(x, 440, 40, 50, 1);
        assert(shows("Pad 41"));
        for (int i = 0; i < 9; i++) flick(x, 40, 440, 50, 1);
        assert(shows("Pad 1"));
    }
    assert(!s_played);
    tap("Pad 2");
    assert(s_played == 1 && !s_fps);
    int lit_color = color_by("Pad 2");
    assert(lit_color != color_by("Pad 1"));
    for (int i = 0; i < 9; i++) flick(150, 440, 40, 50, 1);
    assert(color_by("Pad 41") != lit_color && color_by("Pad 40") != lit_color);   /* the light stays with its pad */
    finger("Pad 41", 2300);
    let_go();
    see("Move Pad 41");
    for (int i = 0; i < 9; i++) flick(150, 40, 440, 50, 1);
    assert(color_by("Pad 2") == lit_color);
    tap("Pad 1");                   /* the last goes first */
    whole(PADS);
    for (int i = 0; i < 9; i++) flick(150, 440, 40, 50, PADS);
    assert(shows("Pad 40"));
    view_close();
    printf("ok\n");
    return 0;
}
