#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "muse_orient_core.h"

static muse_motion_sample_t at(int x, int y, int z)
{
    return (muse_motion_sample_t){ (int16_t)x, (int16_t)y, (int16_t)z };
}

/* Feeds one pose every 50 ms (the poll rate) from t to t + ms, returning the first turn reported, or -1. */
static int hold(muse_orient_t *o, muse_motion_sample_t a, uint32_t *t, uint32_t ms)
{
    int got = -1;
    for (uint32_t end = *t + ms; (int32_t)(end - *t) >= 0; *t += 50) {
        int r = muse_orient_update(o, a, *t);
        if (r >= 0 && got < 0) got = r;
    }
    return got;
}

int main(void)
{
    muse_orient_t o;
    uint32_t t = 0;

    /* Held upright: nothing to do. */
    muse_orient_reset(&o, 0);
    assert(hold(&o, at(0, 1000, 0), &t, 2000) == -1);

    /* Each edge down, held past 300 ms: its turn, once. */
    assert(hold(&o, at(-1000, 0, 0), &t, 250) == -1);
    assert(hold(&o, at(-1000, 0, 0), &t, 200) == 1);
    assert(o.turn == 1);
    assert(hold(&o, at(-1000, 0, 0), &t, 1000) == -1);
    assert(hold(&o, at(0, -1000, 0), &t, 500) == 2);
    assert(hold(&o, at(1000, 0, 0), &t, 500) == 3);
    assert(hold(&o, at(0, 1000, 0), &t, 500) == 0);
    printf("each edge down: its turn after the hold\n");

    /* A brief tilt (200 ms) and back: no turn. */
    assert(hold(&o, at(-1000, 0, 0), &t, 200) == -1);
    assert(hold(&o, at(0, 1000, 0), &t, 1000) == -1);
    assert(o.turn == 0);
    printf("brief tilt: no turn\n");

    /* Flat, face up or face down, keeps the turn; a weak in-plane tilt (400 mg) is still flat. */
    assert(hold(&o, at(-1000, 0, 0), &t, 500) == 1);
    assert(hold(&o, at(20, -30, 1000), &t, 2000) == -1);
    assert(hold(&o, at(10, 10, -1000), &t, 2000) == -1);
    assert(hold(&o, at(0, 400, 900), &t, 2000) == -1);
    assert(o.turn == 1);
    printf("flat keeps the turn\n");

    /* The diagonal and its 1.5x band: no turn; clearly one edge: the turn. */
    assert(hold(&o, at(700, 700, 0), &t, 2000) == -1);
    assert(hold(&o, at(-600, 800, 0), &t, 2000) == -1);   /* 1.33x */
    assert(hold(&o, at(-500, 900, 0), &t, 500) == 0);      /* 1.8x */
    printf("diagonal: no turn\n");

    /* A hold interrupted by flat starts again. */
    assert(hold(&o, at(0, -1000, 0), &t, 200) == -1);
    assert(hold(&o, at(0, 0, 1000), &t, 50) == -1);
    assert(hold(&o, at(0, -1000, 0), &t, 200) == -1);
    assert(hold(&o, at(0, -1000, 0), &t, 150) == 2);
    printf("interrupted hold starts again\n");

    /* Samples more than a second apart: the hold starts again from the later one. */
    muse_orient_reset(&o, 0);
    assert(muse_orient_update(&o, at(-1000, 0, 0), 10000) == -1);
    assert(muse_orient_update(&o, at(-1000, 0, 0), 11500) == -1);
    assert(muse_orient_update(&o, at(-1000, 0, 0), 11700) == -1);
    assert(muse_orient_update(&o, at(-1000, 0, 0), 11800) == 1);
    printf("gap: the hold starts again\n");

    /* Across the millisecond clock's wrap. */
    muse_orient_reset(&o, 0);
    t = UINT32_MAX - 120;
    assert(hold(&o, at(1000, 0, 0), &t, 400) == 3);
    printf("clock wrap\n");

    /* A pickup applies the turn at once, unless flat or on the diagonal. */
    muse_orient_reset(&o, 0);
    assert(muse_orient_settle(&o, at(-100, -700, 650)) == 2 && o.turn == 2);
    assert(muse_orient_settle(&o, at(-100, -700, 650)) == -1);
    assert(muse_orient_settle(&o, at(100, 100, 990)) == -1 && muse_orient_settle(&o, at(600, 600, 500)) == -1);
    assert(o.turn == 2);
    printf("pickup: the turn at once\n");

    /* A reset to the turn on show (a fixed turn chosen in Settings) holds from there. */
    muse_orient_reset(&o, 2);
    t = 0;
    assert(hold(&o, at(0, -1000, 0), &t, 1000) == -1);
    assert(hold(&o, at(0, 1000, 0), &t, 500) == 0);
    printf("reset to the turn on show\n");
    return 0;
}
