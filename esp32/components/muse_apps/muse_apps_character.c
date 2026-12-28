/*
 * Muse's installed characters (muse_character.h): packages of type "avatar" in the app catalog, each with signed code that
 * draws one. Only the chosen one is in memory.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "muse_character.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "muse_app_view.h"
#include "muse_apps_priv.h"
#include "muse_native.h"
#include "muse_settings.h"

static const char *TAG = "character";
static const muse_character_math_t MATH = {sinf, cosf, expf, floorf, sqrtf, powf};

static void *s_module;   /* what draws now, NULL for the built-in one */
static EXT_RAM_BSS_ATTR char s_sha256[MUSE_APPS_SHA_HEX + 1];   /* its package's */
static atomic_int s_shown;
static atomic_bool s_crashed;       /* the built-in one, until an avatar is chosen or installed */
static atomic_bool s_started;       /* until then nothing draws, and LVGL has no lock */

/* The chosen avatar's place among the installed ones, or -1. */
static int chosen(muse_apps_entry_t *e)
{
    char name[MUSE_CHARACTER_NAME_MAX];
    muse_settings_character(name);
    for (int i = 0; muse_apps_store_avatar(i, e); i++) {
        if (!strcmp(e->name, name)) return i;
    }
    return -1;
}

static void show(const muse_character_t *character, void *module)
{
    bool drawing = atomic_load(&s_started);
    if (drawing) muse_app_view_lock();
    muse_ui_set_character(character);
    if (drawing) muse_app_view_unlock();
    heap_caps_free(s_module);   /* no frame draws outside the lock */
    s_module = module;
}

bool muse_apps_character_load(void)
{
    muse_apps_entry_t e;
    int index = atomic_load(&s_crashed) ? -1 : chosen(&e);
    bool read = true;
    if (index < 0) {
        if (s_module) show(NULL, NULL);
        s_sha256[0] = '\0';
    } else if (!s_module || strcmp(s_sha256, e.sha256)) {
        uint8_t *package = NULL;
        size_t len = 0;
        char err[160] = "";
        void *entry = NULL, *module = NULL;
        read = !muse_apps_catalog_read(e.id, &package, &len, err, sizeof(err));
        if (read) {
            module = muse_native_load(package, len, MUSE_CHARACTER_SECTION, MUSE_CHARACTER_MAGIC, MUSE_CHARACTER_API, &entry);
        }
        free(package);
        if (module) {
            show(((muse_character_entry_t)entry)(&MATH), module);
            snprintf(s_sha256, sizeof(s_sha256), "%s", e.sha256);
        } else {
            ESP_LOGW(TAG, "%s can't be used with this firmware: %s", e.name, *err ? err : "build and install it again");
            if (s_module) show(NULL, NULL);
            index = -1;
        }
    }
    atomic_store(&s_shown, index + 1);
    return read;
}

void muse_apps_character_installed(void) { atomic_store(&s_crashed, false); }

void muse_character_start(void)
{
    /* One that crashes the charm doesn't do it again at each start. */
    esp_reset_reason_t why = esp_reset_reason();
    atomic_store(&s_crashed, why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT);
    if (muse_apps_store_load_character(xTaskGetCurrentTaskHandle())) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    atomic_store(&s_started, true);
}

bool muse_character_name(int index, char *name)
{
    muse_apps_entry_t e = {.name = "Jolly"};
    if (index && !muse_apps_store_avatar(index - 1, &e)) return false;
    snprintf(name, MUSE_CHARACTER_NAME_MAX, "%s", e.name);
    return true;
}

int muse_character_shown(void)
{
    return atomic_load(&s_shown);
}

void muse_character_select(int index)
{
    char name[MUSE_CHARACTER_NAME_MAX], before_name[MUSE_CHARACTER_NAME_MAX];
    if (!muse_character_name(index, name)) return;
    muse_settings_character(before_name);
    if (strcmp(name, before_name)) muse_settings_set_character(name);
    atomic_store(&s_crashed, false);
    int before = atomic_exchange(&s_shown, index);   /* at once, and back if it can't be used */
    if (!muse_apps_store_load_character(NULL)) atomic_store(&s_shown, before);
}

bool muse_character_chosen(char *name)
{
    muse_apps_entry_t e;
    if (chosen(&e) < 0) return false;
    snprintf(name, MUSE_CHARACTER_NAME_MAX, "%s", e.name);
    return true;
}

void muse_character_remove(void)
{
    muse_apps_entry_t e;
    if (chosen(&e) >= 0) muse_apps_store_remove(&(muse_apps_origin_t){.from = MUSE_APPS_FROM_VIEW}, e.id);
}
