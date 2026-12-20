/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
/* Registers: https://www.nxp.com/docs/en/data-sheet/PCF85063A.pdf */
#include "pcf85063.h"

#include <time.h>

#include "esp_check.h"
#include "muse_tz.h"

#define ADDR 0x51
#define REG_CONTROL_1 0x00
#define CONTROL_1_RUN 0x00   /* running, 24-hour, 7 pF crystal load: its reset value */
#define REG_SECONDS 0x04     /* then minutes, hours, days, weekdays, months, years, in BCD */
#define OSCILLATOR_STOPPED 0x80

static const char *TAG = "pcf85063";
static i2c_master_dev_handle_t s_dev;

static uint8_t to_bcd(int v) { return (uint8_t)(v / 10 << 4 | v % 10); }
static int from_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

esp_err_t muse_pcf85063_init(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = ADDR,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(bus, &cfg, &s_dev);
}

esp_err_t muse_pcf85063_read(int64_t *utc)
{
    uint8_t reg = REG_SECONDS, r[7];
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "not set up");
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, r, sizeof(r), 50), TAG, "read");
    if (r[0] & OSCILLATOR_STOPPED) {
        return ESP_ERR_INVALID_STATE;
    }
    *utc = muse_tz_seconds(2000 + from_bcd(r[6]), from_bcd(r[5] & 0x1F), from_bcd(r[3] & 0x3F)) +
           from_bcd(r[2] & 0x3F) * 3600 + from_bcd(r[1] & 0x7F) * 60 + from_bcd(r[0]);
    return ESP_OK;
}

esp_err_t muse_pcf85063_write(int64_t utc)
{
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "not set up");
    time_t t = (time_t)utc;
    struct tm tm;
    gmtime_r(&t, &tm);
    const uint8_t run[] = { REG_CONTROL_1, CONTROL_1_RUN };
    const uint8_t time[] = { REG_SECONDS, to_bcd(tm.tm_sec), to_bcd(tm.tm_min), to_bcd(tm.tm_hour), to_bcd(tm.tm_mday),
                             (uint8_t)tm.tm_wday, to_bcd(tm.tm_mon + 1), to_bcd(tm.tm_year % 100) };
    ESP_RETURN_ON_ERROR(i2c_master_transmit(s_dev, run, sizeof(run), 50), TAG, "start");
    return i2c_master_transmit(s_dev, time, sizeof(time), 50);
}
