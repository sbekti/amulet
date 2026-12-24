#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef struct { int slot; size_t unaligned_multi_block_rw_max_chunk_size; } sdmmc_host_t;
typedef struct { struct { int sector_size; } csd; } sdmmc_card_t;
esp_err_t sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *card);
esp_err_t sdmmc_read_sectors(sdmmc_card_t *card, void *out, size_t sector, size_t count);
esp_err_t sdmmc_write_sectors(sdmmc_card_t *card, const void *data, size_t sector, size_t count);
