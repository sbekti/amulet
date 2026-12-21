#pragma once

#include "muse_charm_update.h"
#include "esp_partition.h"

void charm_boot(void);
void charm_recovery(void);
bool charm_request_reset(charm_action_t action);
bool charm_select_previous(void);
bool charm_trial(void);
#if CONFIG_MUSE_CHARM_WIRELESS_BENCH
bool charm_install_bench(const uint8_t sha[32]);
#endif

/* The normal OTA worker also serves a read-only check. */
void ota_charm_download(const char *url, bool install);
bool ota_charm_select(const esp_partition_t *target, const uint8_t *sha);
bool ota_charm_previous_matches(const esp_partition_t *target, const uint8_t *sha);
bool charm_offer(bool install, const char *version, const uint8_t *sha, int64_t bytes, uint8_t flags);
void charm_progress(size_t written);
void charm_result(bool installed, const char *error);
