/* tests/test_microlink_relays.py: how far each relay is (ml_stun_measure_regions), with relays that are sockets here. */
#include "microlink_internal.h"
#include <arpa/inet.h>
#include <assert.h>
#include <time.h>

uint64_t ml_get_time_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000ull + t.tv_nsec / 1000000;
}
void esp_fill_random(void *out, size_t len)
{
    for (size_t i = 0; i < len; i++) ((uint8_t *)out)[i] = rand();
}
void microlink_ip_to_str(uint32_t ip, char *out) { snprintf(out, 16, "%u", ip); }
void ml_bind_underlay(int fd) { assert(fd >= 0); }
bool ml_shutdown_requested(const microlink_t *ml) { return false; }
static bool relay_only;
bool ml_relay_only(void) { return relay_only; }

enum { FAST, SLOW, LATE_ONCE, LOSES_ONE, MUTE, FORGES, UNKNOWN, COUNT };   /* UNKNOWN: the list has no address */
static int sockets[COUNT], asked[COUNT];

static void *serve(void *arg)
{
    int me = (int)(intptr_t)arg;
    uint8_t packet[100];
    struct sockaddr_in from;
    socklen_t len = sizeof(from);
    for (ssize_t n; (n = recvfrom(sockets[me], packet, sizeof(packet), 0, (void *)&from, &len)) > 0;) {
        assert(n == 40 && packet[0] == 0 && packet[1] == 1);
        asked[me]++;
        if (me == MUTE || (me == LOSES_ONE && asked[me] == 1)) continue;
        if (me == SLOW || (me == LATE_ONCE && asked[me] == 1)) usleep(150000);
        if (me == FORGES) packet[10] ^= 1;
        packet[0] = 1;
        sendto(sockets[me], packet, 20, 0, (void *)&from, len);
    }
    return NULL;
}

int main(void)
{
    static microlink_t client;
    ml_derp_region_t regions[COUNT] = {0};
    pthread_t threads[COUNT];
    for (int i = 0; i < COUNT; i++) {
        struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        socklen_t len = sizeof(addr);
        sockets[i] = socket(AF_INET, SOCK_DGRAM, 0);
        assert(!bind(sockets[i], (void *)&addr, len) && !getsockname(sockets[i], (void *)&addr, &len));
        regions[i] = (ml_derp_region_t){.region_id = 1 + i, .node_count = 1};
        regions[i].nodes[0] = (ml_derp_node_t){"relay.test", i == UNKNOWN ? 0 : INADDR_LOOPBACK, ntohs(addr.sin_port), 0};
        pthread_create(&threads[i], NULL, serve, (void *)(intptr_t)i);
    }
    client.derp_regions = regions;
    client.derp_region_count = COUNT;

    relay_only = true;
    ml_stun_measure_regions(&client);
    for (int i = 0; i < COUNT; i++) assert(!regions[i].ms);
    memset(asked, 0, sizeof(asked));
    relay_only = false;

    regions[SLOW].ms = regions[MUTE].ms = 1;   /* measured before: no longer true */
    uint64_t start = ml_get_time_ms();
    ml_stun_measure_regions(&client);
    assert(ml_get_time_ms() - start < 1300);
    assert(regions[FAST].ms && regions[FAST].ms < 100 && asked[FAST] == 3);
    assert(regions[LATE_ONCE].ms && regions[LATE_ONCE].ms < 100);
    assert(regions[SLOW].ms >= 150 && regions[SLOW].ms < 400);
    assert(regions[LOSES_ONE].ms && regions[LOSES_ONE].ms < 100);
    assert(!regions[MUTE].ms && !regions[FORGES].ms && !regions[UNKNOWN].ms && !asked[UNKNOWN]);

    client.derp_region_count = 1;   /* all answer: no need to wait */
    regions[FAST].ms = 0;
    start = ml_get_time_ms();
    ml_stun_measure_regions(&client);
    assert(regions[FAST].ms && ml_get_time_ms() - start < 300);
    return 0;
}
