/* Keeps packets that aren't the charm's own out of Tailscale's network.
 *
 * Forwarding is on for Muse's tunnel (tunnel_netif.c), and lwIP forwards by its routing table alone. So a device on the
 * same Wi-Fi could have the charm send its packets to the owner's other devices, from the charm's own Tailscale address.
 * Muse's computer, behind address translation, could even connect to them.
 * The other way, MicroLink's filter takes only packets for the charm itself (ml_filter.h).
 *
 * lwIP asks this hook before it forwards a packet: 0 drops it, -1 leaves it to lwIP's own checks. The source counts too:
 * ip4_route_src() sends a packet that claims the charm's Tailscale address into the tunnel, wherever it goes.
 * tests/test_tailnet_forward.py runs it on ESP-IDF's lwIP. */
#pragma once

#include "lwip/ip4.h"
#include "lwip/netif.h"

static inline int tailnet_canforward(void)
{
    const struct netif *out = ip4_route_src(ip4_current_src_addr(), ip4_current_dest_addr());
    return out && out->name[0] == 'w' && out->name[1] == 'g' ? 0 : -1;   /* the name wireguardif_init() gives */
}

#define LWIP_HOOK_IP4_CANFORWARD(p, dest) tailnet_canforward()
