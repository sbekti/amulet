/* tests/test_tailnet_forward.py: what ESP-IDF's lwIP forwards between the charm's Wi-Fi, Muse's tunnel and Tailscale. */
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

u32_t sys_now(void) { return 1; }

static struct netif wifi, muse, tailscale;

/* As ESP-IDF's ip4_route_src_hook(): a packet from an interface's address leaves by it. */
struct netif *route_by_source(const ip4_addr_t *src, const ip4_addr_t *dest)
{
    (void)dest;
    struct netif *n;
    if (src && !ip4_addr_isany(src)) {
        NETIF_FOREACH(n) {
            if (ip4_addr_eq(src, netif_ip4_addr(n))) return n;
        }
    }
    return NULL;
}

static struct netif *s_left_by;
static err_t leaves(struct netif *netif, struct pbuf *p, const ip4_addr_t *dest)
{
    (void)p, (void)dest;
    s_left_by = netif;
    return ERR_OK;
}

static err_t start(struct netif *netif)
{
    memcpy(netif->name, netif->state, 2);
    netif->output = leaves;
    netif->mtu = 1280;
    return ERR_OK;
}

static void add(struct netif *netif, char *name, const char *ip, const char *mask)
{
    ip4_addr_t a, m, none = {0};
    assert(ip4addr_aton(ip, &a) && ip4addr_aton(mask, &m));
    assert(netif_add(netif, &a, &m, &none, name, start, ip4_input));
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

int main(void)
{
    lwip_init();
    add(&wifi, "st", "192.168.5.10", "255.255.255.0");
    add(&muse, "tn", "10.77.0.2", "255.255.255.0");
    add(&tailscale, "wg", "100.64.0.1", "255.192.0.0");
    netif_set_default(&wifi);

    /* Nobody's packets go to the owner's devices, also not with the charm's own address on them. */
    assert(!forwarded(&wifi, "192.168.5.99", "100.64.0.2"));
    assert(!forwarded(&wifi, "100.64.0.1", "100.64.0.2"));
    assert(!forwarded(&wifi, "100.64.0.1", "10.20.100.10"));
    assert(!forwarded(&muse, "10.77.0.1", "100.64.0.2"));
    /* Muse's tunnel still reaches the home network and the internet, and gets its answers. */
    assert(forwarded(&muse, "10.77.0.1", "192.168.5.99") == &wifi);
    assert(forwarded(&muse, "10.77.0.1", "203.0.113.1") == &wifi);
    assert(forwarded(&wifi, "192.168.5.99", "10.77.0.1") == &muse);
    puts("ok");
    return 0;
}
