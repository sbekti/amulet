/* tests/test_microlink_relays.py: which relay the charm stays at, and which one a packet takes (ml_relay.c). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ml_relay.h"

static ml_derp_region_t at(uint16_t id, uint16_t ms) { return (ml_derp_region_t){.region_id = id, .ms = ms, .node_count = 1}; }

static uint16_t nearest_while(bool up, uint16_t last_ms, uint16_t other_ms)
{
    ml_derp_region_t map[] = {at(1, other_ms), at(9, last_ms), at(12, 200)};
    return ml_relay_nearest(map, 3, 9, up);
}
static uint16_t nearest(uint16_t last_ms, uint16_t other_ms) { return nearest_while(false, last_ms, other_ms); }

static void choice(void)
{
    assert(nearest(100, 20) == 1);
    assert(nearest(25, 16) == 9);   /* 9 ms faster */
    assert(nearest(25, 14) == 1);   /* 11 ms, and 56 % of the time */
    assert(nearest(100, 70) == 9);  /* 30 ms, but 70 % of the time */
    assert(nearest(0, 150) == 1);   /* the last one doesn't answer */
    assert(nearest_while(true, 0, 150) == 9);   /* ... but its connection is up: only the answers were lost */
    assert(nearest_while(true, 100, 20) == 1);
    ml_derp_region_t map[] = {at(1, 5), at(2, 0), at(3, 0)};
    map[0].avoid = true;
    assert(ml_relay_nearest(map, 3, 3, false) == 3);   /* UDP blocked: the last one */
    assert(ml_relay_nearest(map, 3, 9, false) == 2);   /* ... which this list doesn't have */
    assert(ml_relay_nearest(map, 0, 9, false) == 9);
    map[1].ms = 90, map[2].ms = 100;
    assert(ml_relay_nearest(map, 3, 0, false) == 2);   /* none before: simply the fastest */

    ml_derp_region_t next[] = {at(1, 30), at(2, 10), at(3, 20)};
    assert(ml_relay_next(next, 3, 2) == 3 && ml_relay_next(next, 3, 3) == 1);
    assert(ml_relay_next(next, 3, 1) == 2 && ml_relay_next(next, 3, 2) == 3 && ml_relay_next(next, 3, 3) == 1);   /* in turn */
    assert(ml_relay_next(next, 1, 1) == 1);
}

static ml_relay_t r;
static uint32_t now = UINT32_MAX - 30000;   /* the clock wraps during the test */
static const uint8_t KEY[][32] = {"0 device", "1 device", "2 device", "3 device", "stranger"};
enum { DATA = true, SEARCH = false };
static int route(int device, bool opens) { return ml_relay_route(&r, KEY[device], opens, now); }
static uint16_t wanted(int conn)
{
    uint32_t pause;
    return ml_relay_wanted(&r, conn, now, &pause);
}
static uint32_t pause_of(int conn)
{
    uint32_t pause;
    ml_relay_wanted(&r, conn, now, &pause);
    return pause;
}

static void routes(void)
{
    assert(route(4, DATA) == -1);   /* no nearest one yet */
    ml_relay_stay_at(&r, 1, true);
    ml_relay_connected(&r, 0, 1, now);
    for (int i = 0; i < 4; i++) ml_relay_peer(&r, i, KEY[i], 1 + i);
    assert(route(0, SEARCH) == 0 && route(4, SEARCH) == 0);

    /* Only handshakes and data open one, and nothing else waits for it. */
    assert(route(1, SEARCH) == -1 && !wanted(1) && !wanted(2));
    int one = route(1, DATA);
    assert(one > 0 && wanted(one) == 2 && route(1, DATA) == one && route(1, SEARCH) == -1);
    ml_relay_connected(&r, one, 2, now);
    assert(route(1, SEARCH) == one);

    /* Two at once. A third waits until one was unused for 10 s. */
    now += 5000;
    int two = route(2, DATA);
    assert(two > 0 && two != one && wanted(two) == 3 && route(3, DATA) == -1);
    ml_relay_connected(&r, two, 3, now);
    now += 5000;
    assert(route(3, DATA) == one && wanted(one) == 4 && !r.conn[one].up && route(1, SEARCH) == -1);
    ml_relay_connected(&r, one, 2, now);   /* too late: it is for another now */
    assert(!r.conn[one].up);

    /* Heard on a relay that is open: no need for its own, for 60 s. */
    ml_relay_heard(&r, KEY[1], 1, now);
    assert(route(1, DATA) == 0 && route(1, SEARCH) == 0);
    now += 59999;
    assert(route(1, SEARCH) == 0);
    now += 1;
    assert(route(1, SEARCH) == -1);

    /* Searches don't keep one open. The nearest never closes. */
    assert(route(2, SEARCH) == two);
    assert(!wanted(one) && !wanted(two) && wanted(0) == 1);

    /* A place's next device wasn't heard. */
    ml_relay_heard(&r, KEY[1], 1, now);
    ml_relay_peer(&r, 1, KEY[4], 2);
    assert(route(4, SEARCH) == -1);
    assert(ml_relay_knows(&r, 1, KEY[4], 2) && !ml_relay_knows(&r, 1, KEY[4], 3) && !ml_relay_knows(&r, 1, NULL, 0));
    ml_relay_peer(&r, 1, NULL, 0);
    assert(route(4, SEARCH) == 0);

    /* One that is open becomes the nearest: a relay takes one connection of ours. */
    one = route(2, DATA);
    ml_relay_stay_at(&r, 3, true);
    assert(!wanted(one) && wanted(0) == 3 && route(2, DATA) == 0);
}

static void failures(void)
{
    uint32_t pauses[8];
    for (int i = 0; i < 8; i++) {
        ml_relay_failed(&r, 0, 3, now);
        pauses[i] = pause_of(0);
        now += pauses[i] - 1;
        assert(pause_of(0) == 1);
        now += 1;
        assert(!pause_of(0));
    }
    assert(pauses[0] == 1000 && pauses[1] == 2000 && pauses[5] == 32000 && pauses[6] == 60000 && pauses[7] == 60000);
    assert(r.conn[0].tries >= ML_RELAY_TRIES);

    /* Another region is tried at once, but pauses go on growing. */
    ml_relay_stay_at(&r, 5, false);
    assert(!r.conn[0].tries && !pause_of(0));
    ml_relay_failed(&r, 0, 5, now);
    assert(pause_of(0) == 60000);

    /* One that drops at once has failed; one that lasted starts anew. */
    ml_relay_connected(&r, 0, 5, now);
    ml_relay_failed(&r, 0, 5, now + 1000);
    assert(r.conn[0].tries == 2);
    ml_relay_connected(&r, 0, 5, now);
    now += 60000;
    ml_relay_failed(&r, 0, 5, now);
    assert(r.conn[0].tries == 1 && pause_of(0) == 1000 && !r.conn[0].up);

    /* Measured again: the same one or another is tried at once, with short pauses, and a connection stays. */
    for (uint16_t region = 5; region <= 6; region++) {
        for (int i = 0; i < 8; i++) ml_relay_failed(&r, 0, 5, now);
        ml_relay_stay_at(&r, region, true);
        assert(!r.conn[0].tries && !pause_of(0));
        ml_relay_failed(&r, 0, region, now);
        assert(pause_of(0) == 1000);
    }
    ml_relay_connected(&r, 0, 6, now);
    ml_relay_stay_at(&r, 6, true);
    assert(r.conn[0].up);
}

int main(void)
{
    choice();
    routes();
    failures();
    return 0;
}
