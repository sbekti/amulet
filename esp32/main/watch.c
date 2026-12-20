#include "watch.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app.h"
#include "muse_image_id.h"
#include "muse_restart.h"
#include "muse_state.h"
#include "ota.h"
#include "owner_data.h"
#include "nvs_flash.h"
#include "watch_version.h"
#include "wifi_mgr.h"

#define RELEASE_SERVER "https://github.com/sbekti/xiaomuse/releases/latest/download"
#define ASSET "xiaomuse-s3-216.bin"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static watch_status_t s_status;
static bool s_busy;
/* Written by the UI before starting a worker, then owned by that worker. */
static char s_url[WATCH_SERVER_CAP + sizeof(ASSET) + 1];
static uint8_t s_sha[32];
static bool s_custom;

void watch_forget_offer(void)
{
    portENTER_CRITICAL(&s_lock);
    if (!s_busy) s_status.phase = WATCH_IDLE;
    portEXIT_CRITICAL(&s_lock);
}

void watch_status(watch_status_t *out)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

bool watch_busy(void)
{
    portENTER_CRITICAL(&s_lock);
    bool busy = s_busy;
    portEXIT_CRITICAL(&s_lock);
    return busy;
}

void watch_result(bool installed, const char *error)
{
    portENTER_CRITICAL(&s_lock);
    s_status.phase = installed ? WATCH_RESTARTING : WATCH_FAILED;
    strlcpy(s_status.message, installed ? "Restarting..." : error, sizeof(s_status.message));
    portEXIT_CRITICAL(&s_lock);
}

bool watch_trial(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
           state != ESP_OTA_IMG_VALID;
}

static bool watch_image(uint8_t flags, const char *version)
{
    bool bench = flags & MUSE_BOARD_DESC_F_BENCH;
    uint8_t required = muse_board_desc.flags & ~MUSE_BOARD_DESC_F_BENCH;
    uint32_t parts[3];
    return (flags & ~MUSE_BOARD_DESC_F_BENCH) == required && watch_version(version, bench, parts);
}

static const esp_partition_t *previous(esp_app_desc_t *desc)
{
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    esp_ota_img_states_t state;
    uint8_t head[MUSE_IMAGE_HEAD_BYTES];
    muse_image_info_t info;
    if (!slot || esp_ota_get_state_partition(slot, &state) != ESP_OK || state != ESP_OTA_IMG_VALID ||
        esp_partition_read(slot, 0, head, sizeof(head)) != ESP_OK ||
        muse_image_check(head, sizeof(head), true, &info) != MUSE_IMAGE_OK ||
        esp_ota_get_partition_description(slot, desc) != ESP_OK ||
        !memchr(desc->version, 0, sizeof(desc->version)) || !watch_image(info.flags, desc->version) ||
        !ota_watch_previous_matches(slot, desc->app_elf_sha256) || !esp_ota_check_rollback_is_possible()) return NULL;
    return slot;
}

bool watch_select_previous(void)
{
    esp_app_desc_t desc;
    const esp_partition_t *slot = previous(&desc);
    if (!slot || watch_trial() || strcmp(s_status.previous, desc.version) ||
        !ota_watch_select(slot, desc.app_elf_sha256)) return false;
    muse_restart(MUSE_RESTART_OTA);
    return true;
}

enum { RESET_PREFS = 1, RESET_ALL = 2 };

bool watch_request_reset(watch_action_t action)
{
    if (watch_trial() || (action != WATCH_RESET_PREFS && action != WATCH_ERASE)) return false;
#if CONFIG_MUSE_BENCH_IMAGE
    if (action == WATCH_ERASE) return false;
#endif
    nvs_handle_t h;
    if (nvs_open("owner_data", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_u8(h, "watch_reset", action == WATCH_ERASE ? RESET_ALL : RESET_PREFS) == ESP_OK &&
              nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) muse_restart(MUSE_RESTART_SETUP);
    return ok;
}

static bool resume_reset(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("owner_data", NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK) return false;
    uint8_t reset;
    err = nvs_get_u8(h, "watch_reset", &reset);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK || (reset != RESET_PREFS && reset != RESET_ALL) || watch_trial()) return false;
#if CONFIG_MUSE_BENCH_IMAGE
    if (reset == RESET_ALL) return false;
#endif
    if (!owner_data_watch_reset(reset == RESET_ALL) || nvs_open("owner_data", NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_erase_key(h, "watch_reset") == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) muse_restart(MUSE_RESTART_SETUP);
    return ok;
}

void watch_boot(void)
{
    while (nvs_flash_init() != ESP_OK || !resume_reset()) {
        ESP_LOGE("watch", "Storage or reset incomplete. Keeping apps and radios off.");
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    esp_app_desc_t desc;
    if (previous(&desc)) {
        strlcpy(s_status.previous, desc.version, sizeof(s_status.previous));
        s_status.previous_bench = strchr(desc.version, '+') != NULL;
    } else {
        esp_ota_img_states_t state;
        const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
        if (other && esp_ota_get_state_partition(other, &state) == ESP_OK &&
            (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID)) {
            watch_result(false, "Update failed. Previous version restored.");
        }
    }
    if (!watch_trial()) watch_recovery();
}

bool watch_offer(bool install, const char *version, const uint8_t *sha, int64_t bytes, uint8_t flags)
{
    const esp_app_desc_t *running = esp_app_get_description();
    bool bench = flags & MUSE_BOARD_DESC_F_BENCH;
    if (!watch_image(flags, version) || (bench && !s_custom) || bytes < 8192 ||
        bytes > 4 * 1024 * 1024 || bytes % 4096) {
        watch_result(false, "This update doesn't match your watch.");
        return false;
    }
    if (install && (memcmp(s_sha, sha, 32) || strcmp(s_status.version, version) ||
                    bytes != s_status.bytes || bench != s_status.bench)) {
        watch_result(false, "The update changed since your last check.");
        return false;
    }
    bool newer = memcmp(sha, running->app_elf_sha256, 32) &&
                 watch_upgrade(running->version, version, bench);
    portENTER_CRITICAL(&s_lock);
    if (!newer) {
        s_status.phase = WATCH_CURRENT;
    } else if (!install) {
        memcpy(s_sha, sha, 32);
        strlcpy(s_status.version, version, sizeof(s_status.version));
        s_status.bytes = bytes;
        s_status.bench = bench;
        s_status.phase = WATCH_AVAILABLE;
    } else {
        s_status.previous[0] = 0;
    }
    portEXIT_CRITICAL(&s_lock);
    return install && newer;
}

void watch_progress(size_t written)
{
    portENTER_CRITICAL(&s_lock);
    s_status.percent = written * 100 / s_status.bytes;
    portEXIT_CRITICAL(&s_lock);
}

static void finish(void)
{
    portENTER_CRITICAL(&s_lock);
    s_busy = false;
    portEXIT_CRITICAL(&s_lock);
}

static void worker(void *arg)
{
    watch_action_t action = (watch_action_t)(uintptr_t)arg;
    bool gate = app_setup_gate_try();
    if (!gate || !ota_claim(OTA_OWNER_WIFI)) {
        watch_result(false, "Watch busy. Wait a moment.");
    } else {
        muse_power_t power = muse_state_power();
        if (watch_trial()) {
            watch_result(false, "The watch is still starting.");
        } else if (action == WATCH_PREVIOUS) {
            if (!watch_select_previous()) watch_result(false, "Previous version unavailable.");
        } else if (action == WATCH_ERASE || action == WATCH_RESET_PREFS) {
            if (!watch_request_reset(action)) watch_result(false, "Couldn't start the reset.");
        } else if (!wifi_mgr_is_connected()) {
            watch_result(false, "Connect to Wi-Fi to update.");
        } else if (action == WATCH_INSTALL && !power.usb && power.battery_pct < 30) {
            watch_result(false, "Charge to 30% or connect USB.");
        } else {
            ota_watch_download(s_url, action == WATCH_INSTALL);
        }
        ota_release(OTA_OWNER_WIFI);
    }
    if (gate) app_setup_gate_give();
    finish();
    vTaskDelete(NULL);
}

bool watch_start(watch_action_t action)
{
    portENTER_CRITICAL(&s_lock);
    if (s_busy || (action == WATCH_INSTALL && s_status.phase != WATCH_AVAILABLE)) {
        portEXIT_CRITICAL(&s_lock);
        return false;
    }
    s_busy = true;
    s_status.action = action;
    s_status.phase = action == WATCH_CHECK ? WATCH_CHECKING :
                     action == WATCH_INSTALL ? WATCH_WRITING : WATCH_RESTARTING;
    s_status.percent = 0;
    s_status.message[0] = 0;
    portEXIT_CRITICAL(&s_lock);
    if (action == WATCH_CHECK || action == WATCH_INSTALL) {
        bool custom = watch_server_enabled();
        const char *server = custom ? watch_server() : RELEASE_SERVER;
        char url[sizeof(s_url)];
        size_t n = strlen(server);
        snprintf(url, sizeof(url), "%s%s" ASSET, server, n && server[n - 1] == '/' ? "" : "/");
        if (!n || (action == WATCH_INSTALL && (custom != s_custom || strcmp(url, s_url)))) {
            watch_result(false, n ? "Update server changed." : "Enter a server address in Developer settings.");
            finish();
            return false;
        }
        s_custom = custom;
        strlcpy(s_url, url, sizeof(s_url));
    }
    if (xTaskCreate(worker, "watch_update", 16384, (void *)(uintptr_t)action, 5, NULL) != pdPASS) {
        watch_result(false, "Low memory. Restart and try again.");
        finish();
        return false;
    }
    return true;
}
