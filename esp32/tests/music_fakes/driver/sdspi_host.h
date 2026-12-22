#pragma once
#include "sdmmc_cmd.h"
typedef int sdspi_dev_handle_t;
typedef struct { int host_id, gpio_cs; } sdspi_device_config_t;
#define SDSPI_DEVICE_CONFIG_DEFAULT() {0}
#define SDSPI_HOST_DEFAULT() {0}
esp_err_t sdspi_host_init_device(const sdspi_device_config_t *config, sdspi_dev_handle_t *slot);
esp_err_t sdspi_host_remove_device(sdspi_dev_handle_t slot);
