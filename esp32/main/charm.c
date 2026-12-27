#include "charm.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app.h"
#include "muse_image_id.h"
#include "muse_bootguard.h"
#include "muse_restart.h"
#include "muse_state.h"
#include "ota.h"
#include "owner_data.h"
#include "nvs_flash.h"
#include "charm_version.h"
#include "error_report.h"
#include "wifi_mgr.h"

#define RELEASE_SERVER "https://github.com/sbekti/amulet/releases/latest/download"
#define ASSET "amulet-s3-216.bin"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static charm_status_t s_status;
static bool s_busy;
/* Written by the UI before starting a worker, then owned by that worker. */
static char s_url[CHARM_SERVER_CAP + sizeof(ASSET) + 1];
static uint8_t s_sha[32];
static bool s_custom;

void charm_forget_offer(void)
{
    portENTER_CRITICAL(&s_lock);
    if (!s_busy) s_status.phase = CHARM_IDLE;
    portEXIT_CRITICAL(&s_lock);
}

void charm_status(charm_status_t *out)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

bool charm_busy(void)
{
    portENTER_CRITICAL(&s_lock);
    bool busy = s_busy;
    portEXIT_CRITICAL(&s_lock);
    return busy;
}

void charm_result(bool installed, const char *error)
{
    portENTER_CRITICAL(&s_lock);
    s_status.phase = installed ? CHARM_RESTARTING : CHARM_FAILED;
    strlcpy(s_status.message, installed ? "Restarting..." : error, sizeof(s_status.message));
    portEXIT_CRITICAL(&s_lock);
}

bool charm_trial(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
           state != ESP_OTA_IMG_VALID;
}

/* The bootloader goes back to the other version at the next restart. */
static bool pending(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

static bool charm_image(uint8_t flags, const char *version)
{
    bool bench = flags & MUSE_BOARD_DESC_F_BENCH;
    uint8_t required = muse_board_desc.flags & ~MUSE_BOARD_DESC_F_BENCH;
    uint32_t parts[3];
    return (flags & ~MUSE_BOARD_DESC_F_BENCH) == required && charm_version(version, bench, parts);
}

/* The version in the other slot: one for this charm, that didn't fail to start. */
static const esp_partition_t *other_version(esp_app_desc_t *desc)
{
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    esp_ota_img_states_t state;
    uint8_t head[MUSE_IMAGE_HEAD_BYTES];
    muse_image_info_t info;
    if (!slot || (esp_ota_get_state_partition(slot, &state) == ESP_OK &&
                  (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID)) ||
        esp_partition_read(slot, 0, head, sizeof(head)) != ESP_OK ||
        muse_image_check(head, sizeof(head), true, &info) != MUSE_IMAGE_OK ||
        esp_ota_get_partition_description(slot, desc) != ESP_OK ||
        !memchr(desc->version, 0, sizeof(desc->version)) || !charm_image(info.flags, desc->version)) return NULL;
    return slot;
}

bool charm_select_other(void)
{
    esp_app_desc_t desc;
    const esp_partition_t *slot = other_version(&desc);
    if (!slot || charm_trial() || strcmp(s_status.other, desc.version) ||
        !ota_charm_select(slot, desc.app_elf_sha256)) return false;
    muse_restart(MUSE_RESTART_OTA);
    return true;
}

enum { RESET_PREFS = 1, RESET_ALL = 2 };

bool charm_request_reset(charm_action_t action)
{
    if (charm_trial() || (action != CHARM_RESET_PREFS && action != CHARM_ERASE)) return false;
    nvs_handle_t h;
    if (nvs_open("owner_data", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_u8(h, "watch_reset", action == CHARM_ERASE ? RESET_ALL : RESET_PREFS) == ESP_OK &&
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
    if (err != ESP_OK || (reset != RESET_PREFS && reset != RESET_ALL) || charm_trial()) return false;
    if (!owner_data_charm_reset(reset == RESET_ALL) || nvs_open("owner_data", NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_erase_key(h, "watch_reset") == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) muse_restart(MUSE_RESTART_SETUP);
    return ok;
}

void charm_crash_text(char *out, size_t cap)
{
    const char *version = "", *detail = "";
#if CONFIG_HOMEHUB_ERROR_REPORT
    error_report_crash(&version, &detail);
#endif
    snprintf(out, cap, "%s%s%s", detail, *detail ? "\n" : "", version);
}

void charm_boot(void)
{
    for (int tries = 1; nvs_flash_init() != ESP_OK || !resume_reset(); tries++) {
        ESP_LOGE("link.charm", "Storage or reset incomplete. Keeping apps and radios off.");
        vTaskDelay(pdMS_TO_TICKS(3000));
        if (!pending()) charm_recovery();
        else if (tries == 3) muse_restart(MUSE_RESTART_OTHER);   /* the bootloader goes back to the other version */
    }
    esp_app_desc_t desc;
    const esp_partition_t *slot = other_version(&desc);
    esp_image_metadata_t image;
    if (slot && esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &(esp_partition_pos_t){slot->address, slot->size}, &image) == ESP_OK) {
        strlcpy(s_status.other, desc.version, sizeof(s_status.other));   /* whole and signed: an install can stop halfway */
    } else {
        esp_ota_img_states_t state;
        const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
        if (other && esp_ota_get_state_partition(other, &state) == ESP_OK &&
            (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID)) {
            charm_result(false, "The new version didn't start. This one is back.");
        }
    }
    bool failed = muse_bootguard_mode() == MUSE_BOOT_SAFE;
    if (failed && pending()) muse_restart(MUSE_RESTART_OTHER);
    if (failed || !charm_trial()) charm_recovery();
}

bool charm_offer(bool install, const char *version, const uint8_t *sha, int64_t bytes, uint8_t flags)
{
    const esp_app_desc_t *running = esp_app_get_description();
    bool bench = flags & MUSE_BOARD_DESC_F_BENCH;
    if (!charm_image(flags, version) || (bench && !s_custom) || bytes < 8192 ||
        bytes > 4 * 1024 * 1024 || bytes % 4096) {
        charm_result(false, "This update doesn't match your charm.");
        return false;
    }
    if (install && (memcmp(s_sha, sha, 32) || strcmp(s_status.version, version) ||
                    bytes != s_status.bytes || bench != s_status.bench)) {
        charm_result(false, "The update changed since your last check.");
        return false;
    }
    bool newer = memcmp(sha, running->app_elf_sha256, 32) &&
                 charm_upgrade(running->version, version, bench);
    portENTER_CRITICAL(&s_lock);
    if (!newer) {
        s_status.phase = CHARM_CURRENT;
    } else if (!install) {
        memcpy(s_sha, sha, 32);
        strlcpy(s_status.version, version, sizeof(s_status.version));
        s_status.bytes = bytes;
        s_status.bench = bench;
        s_status.phase = CHARM_AVAILABLE;
    } else {
        s_status.other[0] = 0;
    }
    portEXIT_CRITICAL(&s_lock);
    return install && newer;
}

void charm_progress(size_t written)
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
    charm_action_t action = (charm_action_t)(uintptr_t)arg;
    bool gate = app_setup_gate_try();
    if (!gate || !ota_claim(OTA_OWNER_WIFI)) {
        charm_result(false, "Your charm is busy. Try again.");
    } else {
        muse_power_t power = muse_state_power();
        if (charm_trial()) {
            charm_result(false, "The charm is still starting.");
        } else if (action == CHARM_SWITCH) {
            if (!charm_select_other()) charm_result(false, "That version can't start.");
        } else if (action == CHARM_ERASE || action == CHARM_RESET_PREFS) {
            if (!charm_request_reset(action)) charm_result(false, "Couldn't start the reset.");
        } else if (!wifi_mgr_is_connected()) {
            charm_result(false, "Connect to Wi-Fi to update.");
        } else if (action == CHARM_INSTALL && !power.usb && power.battery_pct < 30) {
            charm_result(false, "Charge to 30% or connect USB.");
        } else {
            ota_charm_download(s_url, action == CHARM_INSTALL);
        }
        ota_release(OTA_OWNER_WIFI);
    }
    if (gate) app_setup_gate_give();
    finish();
    vTaskDelete(NULL);
}

static bool start(charm_action_t action, const uint8_t *expected_sha)
{
    portENTER_CRITICAL(&s_lock);
    if (s_busy || (action == CHARM_INSTALL && s_status.phase != CHARM_AVAILABLE) ||
        (expected_sha && memcmp(expected_sha, s_sha, sizeof(s_sha)))) {
        portEXIT_CRITICAL(&s_lock);
        return false;
    }
    s_busy = true;
    s_status.action = action;
    s_status.phase = action == CHARM_CHECK ? CHARM_CHECKING :
                     action == CHARM_INSTALL ? CHARM_WRITING : CHARM_RESTARTING;
    s_status.percent = 0;
    s_status.message[0] = 0;
    portEXIT_CRITICAL(&s_lock);
    if (action == CHARM_CHECK || action == CHARM_INSTALL) {
        bool custom = charm_server_enabled();
        const char *server = custom ? charm_server() : RELEASE_SERVER;
        char url[sizeof(s_url)];
        size_t n = strlen(server);
        snprintf(url, sizeof(url), "%s%s" ASSET, server, n && server[n - 1] == '/' ? "" : "/");
        if (!n || (action == CHARM_INSTALL && (custom != s_custom || strcmp(url, s_url)))) {
            charm_result(false, n ? "Update server changed." : "Enter a server address in Developer settings.");
            finish();
            return false;
        }
        s_custom = custom;
        strlcpy(s_url, url, sizeof(s_url));
    }
    if (xTaskCreate(worker, "charm_update", 16384, (void *)(uintptr_t)action, 5, NULL) != pdPASS) {
        charm_result(false, "Low memory. Restart and try again.");
        finish();
        return false;
    }
    return true;
}

bool charm_start(charm_action_t action)
{
    return start(action, NULL);
}

#if CONFIG_MUSE_CHARM_OTA
bool charm_install_bench(const uint8_t sha[32])
{
    return charm_server_enabled() && start(CHARM_INSTALL, sha);
}
#endif
