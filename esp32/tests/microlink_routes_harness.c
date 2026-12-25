/* tests/test_microlink_routes.py: networks behind a subnet router, on MicroLink as tools/amulet/microlink.patch leaves it.
 * MicroLink's own test has the two real WireGuard ends, "device" and "server", and the wire between them. */
#define main roaming_main
#include "test_wg_roaming.c"
#undef main
#include "ml_routes.h"

/* lwIP's core lock is one that a thread can't take twice. */
static int s_locked;
void core_lock(void) { REQUIRE(!s_locked++); }
void core_unlock(void) { REQUIRE(!--s_locked); }

static bool usable(const char *cidr)
{
    ml_route_t route;
    return ml_routes_parse(cidr, &route, 1) == 1 && ml_route_is_private(&route);
}

static struct wireguard_route net(int a, int b, int c, int len)
{
    ip_addr_t address;
    IP_ADDR4(&address, a, b, c, 0);
    return (struct wireguard_route){ ip4_addr_get_u32(ip_2_ip4(&address)), lwip_htonl(0xFFFFFFFFu << (32 - len)), 0 };
}

static struct pbuf *packet(const uint8_t from[4], const uint8_t to[4])
{
    uint8_t inner[28] = {0x45, 0, 0, sizeof(inner), 0, 0, 0, 0, 64, 17};
    memcpy(inner + 12, from, 4);
    memcpy(inner + 16, to, 4);
    struct pbuf *p = pbuf_alloc(PBUF_RAW, sizeof(inner), PBUF_RAM);
    memcpy(p->payload, inner, sizeof(inner));
    return p;
}

static const uint8_t DEVICE[] = {100, 64, 0, 1}, HOME[] = {10, 20, 100, 10};

/* The device's packet for a computer behind the server. */
static err_t to_home(void)
{
    ip4_addr_t dest;
    struct pbuf *p = packet(DEVICE, HOME);
    IP4_ADDR(&dest, HOME[0], HOME[1], HOME[2], HOME[3]);
    err_t err = device_side.netif.output(&device_side.netif, p, &dest);
    pbuf_free(p);
    return err;
}

/* That computer's packet, through the server. Whether the device takes it. */
static bool from_home(void)
{
    ip4_addr_t dest;
    unsigned before = device_side.delivered;
    struct pbuf *p = packet(HOME, DEVICE);
    IP4_ADDR(&dest, 100, 64, 0, 1);
    REQUIRE(server_side.netif.output(&server_side.netif, p, &dest) == ERR_OK);
    pbuf_free(p);
    deliver(&device_side, server_side.wire, server_side.wire_len, &SERVER_ADDR, SERVER_PORT);
    return device_side.delivered > before;
}

static void test_which_routes_count(void)
{
    CHECK(usable("10.20.0.0/16") && usable("172.16.0.0/12") && usable("192.168.18.0/24") && usable("10.1.2.3/32"));
    CHECK(!usable("0.0.0.0/0") && !usable("0.0.0.0/1") && !usable("8.8.8.0/24") && !usable("192.0.0.0/8") && !usable("8.0.0.0/6"));
    CHECK(!usable("100.64.0.0/10") && !usable("100.64.0.2/32") && !usable("::/0") && !usable("fd7a:115c:a1e0::1/128"));
}

static void test_routes_come_and_go(struct netif *netif, u8_t server)
{
    struct wireguard_route home = net(10, 20, 100, 24), site = net(10, 20, 0, 16), other = net(192, 168, 7, 24);
    CHECK(to_home() == ERR_RTE && !from_home());
    CHECK(wireguardif_set_routes(netif, server, &home, 1) == 1);
    CHECK(to_home() == ERR_OK && from_home());

    /* The most specific route wins, both for sending and against a peer that claims another's network. */
    u8_t second = 1 - server;
    device_side.dev->peers[second].valid = true;
    CHECK(wireguardif_set_routes(netif, second, &site, 1) == 1);
    CHECK(to_home() == ERR_OK && from_home());
    CHECK(wireguardif_set_routes(netif, server, &site, 1) == 1 && wireguardif_set_routes(netif, second, &home, 1) == 1);
    CHECK(!from_home());
    device_side.dev->peers[second].valid = false;
    wireguardif_set_routes(netif, second, NULL, 0);

    CHECK(wireguardif_set_routes(netif, server, &other, 1) == 1);   /* withdrawn */
    CHECK(to_home() == ERR_RTE && !from_home());

    struct wireguard_route many[WIREGUARD_ROUTES + 1];
    for (int i = 0; i <= WIREGUARD_ROUTES; i++) many[i] = net(10, i, 0, 16);
    CHECK(wireguardif_set_routes(netif, server, many, WIREGUARD_ROUTES + 1) == WIREGUARD_ROUTES);
}

static void test_a_removed_peer_leaves_no_route(struct netif *netif, u8_t server)
{
    struct wireguard_route home = net(10, 20, 100, 24);
    CHECK(wireguardif_set_routes(netif, server, &home, 1) == 1);
    CHECK(wireguardif_remove_peer(netif, server) == ERR_OK);
    CHECK(add_peer(&device_side, &server_side, 2, &SERVER_ADDR, SERVER_PORT) == server);   /* the place's next owner */
    CHECK(to_home() == ERR_RTE);
}

/* Only traffic opens a session. A lost handshake is sent again with the next packet, but not at once. */
static void test_traffic_opens_a_session(struct netif *netif, u8_t server)
{
    struct wireguard_route home = net(10, 20, 100, 24);
    CHECK(wireguardif_set_routes(netif, server, &home, 1) == 1);
    unsigned sent = device_side.sent;
    clock_ms += 60000;
    wireguardif_periodic(netif);
    CHECK(device_side.sent == sent);
    CHECK(to_home() == ERR_CONN);
    wireguardif_periodic(netif);
    CHECK(device_side.sent == sent + 1 && device_side.wire[0] == MESSAGE_HANDSHAKE_INITIATION);
    CHECK(to_home() == ERR_CONN);
    wireguardif_periodic(netif);
    CHECK(device_side.sent == sent + 1);
    clock_ms += 6000;
    wireguardif_periodic(netif);
    CHECK(device_side.sent == sent + 2);

    wireguardif_remove_peer(&server_side.netif, 0);
    add_peer(&server_side, &device_side, 1, NULL, 0);
    deliver(&server_side, device_side.wire, device_side.wire_len, &DEVICE_ADDR, DEVICE_PORT);
    REQUIRE(server_side.wire[0] == MESSAGE_HANDSHAKE_RESPONSE);
    deliver(&device_side, server_side.wire, server_side.wire_len, &SERVER_ADDR, SERVER_PORT);
    CHECK(to_home() == ERR_OK && device_side.wire[0] == MESSAGE_TRANSPORT_DATA);
    unsigned before = server_side.delivered;
    deliver(&server_side, device_side.wire, device_side.wire_len, &DEVICE_ADDR, DEVICE_PORT);
    CHECK(server_side.delivered == before + 1);
}

int main(void)
{
    IP_ADDR4(&DEVICE_ADDR, 192, 168, 1, 10);
    IP_ADDR4(&SERVER_ADDR, 203, 0, 113, 5);
    test_which_routes_count();
    establish();
    struct netif *netif = &device_side.netif;
    u8_t server = server_index_on_device;
    test_routes_come_and_go(netif, server);
    test_a_removed_peer_leaves_no_route(netif, server);
    test_traffic_opens_a_session(netif, server);
    for (struct side *s = &device_side; s; s = s == &device_side ? &server_side : NULL) {
        wireguardif_shutdown(&s->netif);
        wireguardif_free(&s->netif);
    }
    CHECK(live_pbufs == 0 && live_blocks == 0);
    return failures != 0;
}
