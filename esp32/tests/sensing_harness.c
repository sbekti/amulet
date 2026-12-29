#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "muse_sensing_core.h"

static muse_sensing_core_t s;
static uint32_t us = UINT32_MAX - 3000000;   /* the clock wraps during these */

static float noise(void)
{
    float sum = 0;
    for (int i = 0; i < 12; i++) sum += (float)rand() / (float)RAND_MAX;
    return sum - 6;
}

/* A frame of a room: how much of the signal comes by way of someone who walks, and the receiver's gain. */
static bool frame(float walks, float gain, uint32_t after)
{
    static float t;
    int8_t csi[MUSE_SENSING_CSI];
    us += after;
    t += after / 1e6f;
    for (int k = 0; k < 64; k++) {
        float re = 24 + 6 * sinf(k * .3f) + walks * cosf(t * 8 + k * .4f), im = walks * sinf(t * 7 + k * .2f);
        csi[2 * k] = (int8_t)lroundf(im * gain + noise());
        csi[2 * k + 1] = (int8_t)lroundf(re * gain + noise());
    }
    return muse_sensing_add(&s, us, csi, false);
}

static float activity(void)
{
    int8_t levels[MUSE_SENSING_BINS];
    float sum = 0;
    assert(muse_sensing_levels(&s, levels));
    for (int i = 0; i < MUSE_SENSING_BINS; i++) sum += levels[i] / 127.0f / MUSE_SENSING_BINS;
    return sum;
}

int main(void)
{
    int8_t levels[MUSE_SENSING_BINS];
    for (int i = 0; i < MUSE_SENSING_FEW - 1; i++) assert(frame(0, 1, 10000));
    assert(!muse_sensing_levels(&s, levels));
    frame(0, 1, 10000);
    assert(muse_sensing_levels(&s, levels));   /* a quarter of a second */
    for (int i = 0; i < 40; i++) frame(0, 1, 10000);
    for (int i = 0; i < 300; i++) {
        frame(0, i % 7 ? 1 : 1.3f, 9000 + rand() % 2500);   /* its gain jumps, its frames are a little early or late */
        assert(activity() < 0.1f);
    }
    puts("an empty room is still");

    for (int i = 0; i < 90; i++) frame(5, i % 7 ? 1 : 1.3f, 9000 + rand() % 2500);
    assert(activity() > 0.5f);
    for (int i = 0; i < 90; i++) frame(5, 0.4f, 10000);
    assert(activity() > 0.3f);
    puts("someone walks, with a strong signal or a weak one");

    for (int i = 0; i < 60; i++) frame(0, 1, 10000);
    assert(activity() < 0.1f);
    puts("0.6 s later it is still again");

    assert(!frame(0, 1, 2000) && frame(0, 1, 8000));   /* the router's own frame between two answers */
    for (int i = 0; i < 90; i++) frame(5, 1, 33333);
    assert(activity() > 0.3f);   /* a router that answers a third of the pings */
    for (int i = 0; i < 60; i++) frame(0, 1, 100000);
    assert(!muse_sensing_levels(&s, levels));
    puts("too few frames say nothing");

    memset(&s, 0, sizeof(s));
    for (int same = 0; same < 12; same += 11) {   /* no signal, and one that never changes */
        int8_t csi[MUSE_SENSING_CSI];
        for (int i = 0; i < MUSE_SENSING_CSI; i++) csi[i] = (int8_t)(same + (same ? i % 7 : 0));
        for (int i = 0; i < 60; i++) muse_sensing_add(&s, us += 10000, csi, false);
        assert(activity() == 0);
    }

    /* Which bin is which: only the lowest frequency's power moves, without a second channel and with one. */
    for (int wide = 0; wide < 2; wide++) for (int i = 0; i < 60; i++) {
        int8_t csi[MUSE_SENSING_CSI];
        for (int k = 0; k < 64; k++) csi[2 * k] = 0, csi[2 * k + 1] = 20;
        csi[2 * (wide ? 6 : 38) + 1] = (int8_t)(20 + 10 * sinf(i * .3f));
        muse_sensing_add(&s, us += 10000, csi, wide);
        const float *power = s.power[(s.next + MUSE_SENSING_FRAMES - 1) % MUSE_SENSING_FRAMES];
        for (int k = 2; k < MUSE_SENSING_BINS; k++) assert(power[k] == power[1]);
        assert(csi[2 * (wide ? 6 : 38) + 1] == 20 || fabsf(power[0] - power[1]) > 0.05f);
    }
    return 0;
}
