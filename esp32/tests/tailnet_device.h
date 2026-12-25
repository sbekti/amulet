/* MicroLink's tunnel for the lwIP tests: its real choice of what goes in (ml_tunnel.c), with peers and routes set here. */
#pragma once

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "ml_tunnel.h"
#include "wireguard.h"
#include "wireguard-filter.h"

static struct wireguard_device s_device;

bool wireguard_expired(uint32_t created_ms, uint32_t valid_s) { return (void)created_ms, (void)valid_s, false; }

/* As ESP-IDF's: a packet from an interface's address leaves by it. */
struct netif *ip4_route_src_hook(const ip4_addr_t *src, const ip4_addr_t *dest)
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

/* A peer at a Tailscale address, and the network behind it, or NULL. */
static void add_device(int i, const char *address, const char *network, const char *mask)
{
    struct wireguard_peer *peer = &s_device.peers[i];
    ip4_addr_t a, m;
    peer->valid = peer->allowed_source_ips[0].valid = true;
    assert(ip4addr_aton(address, &a));
    ip_addr_copy_from_ip4(peer->allowed_source_ips[0].ip, a);
    IP_ADDR4(&peer->allowed_source_ips[0].mask, 255, 255, 255, 255);
    if (network) {
        assert(ip4addr_aton(network, &a) && ip4addr_aton(mask, &m));
        s_device.routes[i] = (struct wireguard_route){ a.addr, m.addr, (uint8_t)i };
    }
}

/* lwIP's core lock is one that a thread can't take twice. */
static int s_locked;
void core_lock(void) { assert(!s_locked++); }
void core_unlock(void) { assert(!--s_locked); }
