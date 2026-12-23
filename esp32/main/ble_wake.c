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

// Bluetooth wakes the CPU before each radio event by a timer. When the RC slow
// clock times light sleep and the controller runs on the main crystal, ESP-IDF
// (bt.c, btdm_sleep_enter_phase1_wrapper) sets it 7 % of the sleep early for the
// RC clock's drift, and the CPU waits that long at every event. The clock is
// calibrated before each light sleep, so 2 % is enough. The linker wraps the
// timer calls (main/CMakeLists.txt).

#include <string.h>

#include "esp_attr.h"
#include "esp_idf_version.h"
#include "esp_timer.h"

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(6, 0, 0) || ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 1, 0)
#error "ble_wake.c is verified on ESP-IDF v6.0.x only: check the wake-up timer in bt.c on this IDF"
#endif

#define IDF_EARLY_PERCENT 7   // BTDM_RTC_SLOW_CLK_RC_DRIFT_PERCENT
#define EARLY_PERCENT 2
#define EARLY_MIN_US 1800     // BTDM_MIN_TIMER_UNCERTAINTY_US

static DRAM_ATTR esp_timer_handle_t s_wake;

esp_err_t __real_esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out);
esp_err_t __real_esp_timer_start_once(esp_timer_handle_t timer, uint64_t us);

esp_err_t __wrap_esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) {
    esp_err_t err = __real_esp_timer_create(args, out);
    if (err == ESP_OK && args->name && strcmp(args->name, "btSlp") == 0) s_wake = *out;
    return err;
}

esp_err_t IRAM_ATTR __wrap_esp_timer_start_once(esp_timer_handle_t timer, uint64_t us) {
    if (timer && timer == s_wake) {
        uint64_t sleep_us = us * 100 / (100 - IDF_EARLY_PERCENT);
        if (sleep_us - us > EARLY_MIN_US) {
            uint64_t early_us = sleep_us * EARLY_PERCENT / 100;
            us = sleep_us - (early_us > EARLY_MIN_US ? early_us : EARLY_MIN_US);
        }
    }
    return __real_esp_timer_start_once(timer, us);
}
