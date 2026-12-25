#pragma once
struct netif;
struct ip4_addr;
struct netif *route_by_source(const struct ip4_addr *src, const struct ip4_addr *dest);
