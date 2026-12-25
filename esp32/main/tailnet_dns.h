#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TAILNET_DNS_DOMAINS 4
#define TAILNET_DNS_SERVERS 2
#define TAILNET_DNS_NAME 64

/* Copies the domain at index and its servers' addresses (host byte order; 0: none). False past the last. */
bool tailnet_dns_domain(int index, char name[TAILNET_DNS_NAME], uint32_t servers[TAILNET_DNS_SERVERS]);
