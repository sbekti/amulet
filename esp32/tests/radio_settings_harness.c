/* muse_settings.c on the host (tests/test_radio_settings.py): what stays on while the charm sleeps, and the screen's
 * timeout, by default and as an update finds them saved. */
#include <assert.h>
#include <stdio.h>
#include "esp_log.h"
/* Keep the log tag referenced with the host stubs. */
#undef ESP_LOGI
#undef ESP_LOGW
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#include "muse_settings.c"

static struct { const char *key; int value; } saved[4];   /* what the store holds */

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_FAIL; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { *h = 1; return ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *v, size_t *n) { return ESP_FAIL; }
esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }

static int find(const char *key)
{
    for (int i = 0; i < 4; i++) {
        if (saved[i].key && !strcmp(saved[i].key, key)) return saved[i].value;
    }
    return -1;
}
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v)
{
    int value = find(key);
    if (value >= 0) *v = (uint8_t)value;
    return value >= 0 ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *v)
{
    int value = find(key);
    if (value >= 0) *v = (uint16_t)value;
    return value >= 0 ? ESP_OK : ESP_FAIL;
}
static const char *last_key;
static int last_value;
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v) { last_key = key; last_value = v; return ESP_OK; }

int main(void)
{
    assert(muse_settings_init() == ESP_OK);
    assert(muse_settings_ble_asleep() && !muse_settings_wifi_asleep() && muse_settings_sleep_s() == 30);

    saved[0] = (__typeof__(saved[0])){ "ble_asleep", 0 };
    saved[1] = (__typeof__(saved[0])){ "wifi_asleep", 1 };
    saved[2] = (__typeof__(saved[0])){ "sleep_s", 120 };
    saved[3] = (__typeof__(saved[0])){ "nap_s", 30 };   /* an older version's, which nothing reads */
    assert(muse_settings_init() == ESP_OK);
    assert(!muse_settings_ble_asleep() && muse_settings_wifi_asleep() && muse_settings_sleep_s() == 120);

    muse_settings_set_wifi_asleep(false);
    assert(!muse_settings_wifi_asleep() && !strcmp(last_key, "wifi_asleep") && last_value == 0);
    assert(!muse_settings_ble_stays_on());
    muse_settings_set_keep_unlocked(true);   /* the phone unlocks the charm, so it must reach it */
    assert(muse_settings_ble_stays_on());
    puts("PASS radio settings");
    return 0;
}
