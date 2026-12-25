/* Sends packets for a network behind a Tailscale subnet router into the tunnel (microlink_route()).
 *
 * lwIP asks this hook twice. From ip4_route(), without a source, only once no local network has the destination: there
 * the tunnel may answer. From ip4_route_src() it asks before that, with the socket's address, 0.0.0.0 included: there
 * ESP-IDF's own answer stands, or the tunnel would take the traffic of a home network that the charm is on.
 * tests/test_tailnet_forward.py runs it on ESP-IDF's lwIP. */
#pragma once

#include "lwip/ip4_addr.h"

struct netif;
struct netif *ip4_route_src_hook(const ip4_addr_t *src, const ip4_addr_t *dest);
struct netif *microlink_route(const ip4_addr_t *dest);

#undef LWIP_HOOK_IP4_ROUTE_SRC
#define LWIP_HOOK_IP4_ROUTE_SRC(src, dest) ((src) ? ip4_route_src_hook(src, dest) : microlink_route(dest))
