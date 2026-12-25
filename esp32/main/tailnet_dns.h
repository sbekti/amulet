#pragma once

#include <stdbool.h>
#include "cJSON.h"

/* DNSConfig of Tailscale's settings (tailcfg.DNSConfig), as MicroLink gets it. NULL: unchanged, or with first, the first
 * settings of a connection, none. Any task. */
void microlink_dns_config(const cJSON *config, bool first);
