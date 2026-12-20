#pragma once

#include "muse_watch_update.h"
#include "esp_partition.h"

void watch_boot(void);
void watch_recovery(void);
bool watch_request_reset(watch_action_t action);
bool watch_select_previous(void);
bool watch_trial(void);

/* The normal OTA worker also serves a read-only check. */
void ota_watch_download(const char *url, bool install);
bool ota_watch_select(const esp_partition_t *target, const uint8_t *sha);
bool ota_watch_previous_matches(const esp_partition_t *target, const uint8_t *sha);
bool watch_offer(bool install, const char *version, const uint8_t *sha, int64_t bytes, uint8_t flags);
void watch_progress(size_t written);
void watch_result(bool installed, const char *error);
