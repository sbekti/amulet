/* tests/test_tailnet_forward.py: which way ESP-IDF's lwIP sends the charm's own packets, and what it forwards between its
 * Wi-Fi, Muse's tunnel and Tailscale. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lwip/inet_chksum.h"
#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/prot/ip4.h"
#include "lwip/dns.h"
#include "tailnet_device.h"

u32_t sys_now(void) { return 1; }

static struct netif wifi, muse, tailscale;

static struct netif *s_left_by;
static err_t leaves(struct netif *netif, struct pbuf *p, const ip4_addr_t *dest)
{
    (void)p, (void)dest;
    s_left_by = netif;
    return ERR_OK;
}

static err_t start(struct netif *netif)
{
    netif->output = leaves;
    netif->mtu = 1280;
    return ERR_OK;
}

static void add(struct netif *netif, char *name, const char *ip, const char *mask)
{
    ip4_addr_t a, m, none = {0};
    assert(ip4addr_aton(ip, &a) && ip4addr_aton(mask, &m));
    assert(netif_add(netif, &a, &m, &none, &s_device, start, ip4_input));
    memcpy(netif->name, name, 2);
    netif_set_up(netif);
    netif_set_link_up(netif);
}

/* Where a packet that comes in on inp goes, or NULL. */
static struct netif *forwarded(struct netif *inp, const char *from, const char *to)
{
    struct pbuf *p = pbuf_alloc(PBUF_LINK, IP_HLEN + 8, PBUF_RAM);
    struct ip_hdr *h = p->payload;
    ip4_addr_t src, dest;
    assert(ip4addr_aton(from, &src) && ip4addr_aton(to, &dest));
    memset(h, 0, p->len);
    IPH_VHL_SET(h, 4, 5);
    IPH_LEN_SET(h, lwip_htons(p->tot_len));
    IPH_TTL_SET(h, 64);
    IPH_PROTO_SET(h, 253);   /* for experiments: none that lwIP answers */
    ip4_addr_copy(h->src, src);
    ip4_addr_copy(h->dest, dest);
    IPH_CHKSUM_SET(h, inet_chksum(h, IP_HLEN));
    s_left_by = NULL;
    assert(inp->input(p, inp) == ERR_OK);
    return s_left_by;
}

static ip4_addr_t address(const char *text)
{
    ip4_addr_t a;
    assert(ip4addr_aton(text, &a));
    return a;
}

/* Which way the charm's own packet goes, from a socket without an address, and the same without a socket. */
static struct netif *sent(const char *to)
{
    ip4_addr_t any = {0}, dest = address(to);
    assert(ip4_route_src(&any, &dest) == ip4_route(&dest));
    return ip4_route(&dest);
}

static void test_own_packets(void)
{
    /* The charm's own packets for the network behind the router: through it, and by Wi-Fi once the charm is there. */
    assert(sent("10.20.100.10") == &tailscale && sent("100.64.0.2") == &tailscale);
    assert(sent("203.0.113.1") == &wifi && sent("192.168.5.99") == &wifi && sent("10.99.0.1") == &wifi);
    ip4_addr_t home = address("10.20.100.134"), dest = address("10.20.100.10");
    netif_set_ipaddr(&wifi, &home);
    assert(sent("10.20.100.10") == &wifi && sent("100.64.0.2") == &tailscale);
    assert(ip4_route_src(&home, &dest) == &wifi);

    /* A name server stays outside, or Tailscale couldn't connect again. */
    ip_addr_t name_server;
    assert(ipaddr_aton("10.20.7.7", &name_server) && sent("10.20.7.7") == &tailscale);
    dns_setserver(0, &name_server);
    assert(sent("10.20.7.7") == &wifi);
    dns_setserver(0, NULL);
    ip4_addr_t back = address("192.168.5.10");
    netif_set_ipaddr(&wifi, &back);
}

static void test_forwarding(void)
{
    /* Nobody's packets go to the owner's devices, also not with the charm's own address on them. */
    assert(!forwarded(&wifi, "192.168.5.99", "100.64.0.2"));
    assert(!forwarded(&wifi, "100.64.0.1", "100.64.0.2"));
    assert(!forwarded(&wifi, "100.64.0.1", "10.20.100.10"));
    assert(!forwarded(&muse, "10.77.0.1", "100.64.0.2"));
    assert(!forwarded(&wifi, "192.168.5.99", "10.20.100.10"));
    assert(!forwarded(&muse, "10.77.0.1", "10.20.100.10"));
    /* Muse's tunnel still reaches the home network and the internet, and gets its answers. */
    assert(forwarded(&muse, "10.77.0.1", "192.168.5.99") == &wifi);
    assert(forwarded(&muse, "10.77.0.1", "203.0.113.1") == &wifi);
    assert(forwarded(&wifi, "192.168.5.99", "10.77.0.1") == &muse);
}

int main(void)
{
    lwip_init();
    add(&wifi, "st", "192.168.5.10", "255.255.255.0");
    add(&muse, "tn", "10.77.0.2", "255.255.255.0");
    add(&tailscale, "wg", "100.64.0.1", "255.192.0.0");
    netif_set_default(&wifi);
    add_device(0, "100.64.0.2", "10.20.0.0", "255.255.0.0");
    add_device(1, "100.64.0.3", NULL, NULL);
    assert(ip4_route(&(ip4_addr_t){address("10.20.100.10").addr}) == &wifi);   /* Tailscale isn't up yet */
    ml_tunnel_set(&tailscale);

    /* While no peer has a session the tunnel's link is down. The first packet has to get through all the same. */
    for (int up = 1; up >= 0; up--) {
        if (!up) netif_set_link_down(&tailscale);
        test_own_packets();
        test_forwarding();
    }
    puts("ok");
    return 0;
}
