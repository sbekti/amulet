#include "charm.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "muse_board.h"
#include "muse_bootguard.h"
#include "muse_restart.h"
#include "reset_reason.h"

static const muse_board_t *board;

static lv_obj_t *line(int y, const char *text, uint32_t highlight)
{
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_obj_set_pos(label, 32, y);
    lv_obj_set_width(label, 416);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_pad_hor(label, 6, 0);
    lv_obj_set_style_pad_ver(label, 4, 0);
    lv_obj_set_style_text_line_space(label, 0, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(highlight ? 0x000088 : 0xffffff), 0);
    if (highlight) {
        lv_obj_set_style_bg_color(label, lv_color_hex(highlight), 0);
        lv_obj_set_style_bg_opa(label, LV_OPA_COVER, 0);
    }
    lv_label_set_text(label, text);
    return label;
}

static void paint(const char *title, const char *detail, const char *const items[], int count, int selected)
{
    if (!board->display_lock(-1)) return;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x000088), 0);
    line(32, title, 0xdddddd);
    line(70, detail, 0);
    for (int i = 0; i < count; i++) line(172 + i * 36, items[i], selected == i ? 0xffdf55 : 0);
    if (count) {
        lv_obj_t *keys = line(410, "Left " LV_SYMBOL_UP "      Middle OK      Right " LV_SYMBOL_DOWN, 0);
        lv_obj_set_style_text_align(keys, LV_TEXT_ALIGN_CENTER, 0);
    }
    board->display_unlock();
}

/* Every screen here waits on this, and none turns the panel off: 2 minutes without a press power the charm off. */
static unsigned buttons(void)
{
    static int64_t active_us;
    vTaskDelay(pdMS_TO_TICKS(10));
    unsigned edges = board->poll_buttons();
    int64_t now = esp_timer_get_time();
    if (edges) active_us = now;
    if (now - active_us >= 2 * 60 * 1000000LL) {
        active_us = now;   /* tries again later if it can't */
        board->power_off();
    }
    return edges;
}

static int menu(const char *title, const char *detail, const char *const items[], int count)
{
    int index = 0;
    bool pressed = false;
    paint(title, detail, items, count, index);
    for (;;) {
        unsigned edges = buttons();
        if (edges & MUSE_BTN_POWER_PRESS) pressed = true;
        if (pressed && (edges & MUSE_BTN_POWER_RELEASE)) return index;
        if (edges & (MUSE_BTN_AUX_PRESS | MUSE_BTN_TALK_PRESS)) {
            index = (index + (edges & MUSE_BTN_AUX_PRESS ? count - 1 : 1)) % count;
            paint(title, detail, items, count, index);
        }
    }
}

static void info(const char *detail)
{
    const char *items[] = {"Back"};
    menu("Recovery", detail, items, 1);
}

static bool confirm(const char *question, const char *text, const char *action)
{
    const char *items[] = {"Cancel", action};
    return menu(question, text, items, 2) == 1;
}

static void device_info(void)
{
    muse_power_t power = {.battery_pct = -1};
    board->read_power(&power);
    const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
    esp_ota_img_states_t state;
    esp_app_desc_t desc;
    const uint8_t *id = esp_app_get_description()->app_elf_sha256;
    char text[200], battery[12] = "--";
    if (power.battery_pct >= 0) snprintf(battery, sizeof(battery), "%d%%", power.battery_pct);
    snprintf(text, sizeof(text), "%s  %02x%02x%02x%02x\nBattery %s  USB %s\nReset %.15s\n%s %s",
             esp_ota_get_running_partition()->label, id[0], id[1], id[2], id[3], battery,
             power.usb ? "on" : "off", reset_reason_name(esp_reset_reason()), other ? other->label : "-",
             other && esp_ota_get_state_partition(other, &state) == ESP_OK &&
             (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID) ? "rolled back" :
             other && esp_ota_get_partition_description(other, &desc) == ESP_OK ? "occupied" : "empty");
    const char *items[] = {"Back"};
    menu("Device Info", text, items, 1);
}

static void reset_options(void)
{
    const char *items[] = {"Back", "Reset Preferences", "Factory Reset"};
    int choice = menu("Reset Options", "Factory reset erases\nall personal data.", items, 3);
    if (!choice) return;
    if (choice == 1) {
        if (!confirm("Reset Preferences?", "Restores defaults. Keeps accounts,\npasscode, saved networks,\napps and files.",
                     "Reset")) return;
        if (!charm_request_reset(CHARM_RESET_PREFS)) info("Couldn't start the reset.");
        return;
    }
    paint("Erase This Charm?", "Erases your data, SDK token\nand the other version.\n\nHold Right for 3 seconds.\nMiddle cancels.",
          NULL, 0, -1);
    int64_t start = 0;
    for (;;) {
        unsigned edges = buttons();
        if (edges & (MUSE_BTN_POWER_RELEASE | MUSE_BTN_AUX_PRESS | MUSE_BTN_TALK_RELEASE)) return;
        if (edges & MUSE_BTN_TALK_PRESS) start = esp_timer_get_time();
        if (start && esp_timer_get_time() - start >= 3000000) {
            if (!charm_request_reset(CHARM_ERASE)) info("Couldn't start the reset.");
            return;
        }
    }
}

/* Safe Mode runs no Muse and no menu: this says why the charm seems off, and how to leave. The key watch does the rest
 * (muse_bootguard_safe_watch). Dark after 2 minutes, and from the start if it may have crashed here the last time. */
void charm_safe_screen(void)
{
    esp_reset_reason_t reset = esp_reset_reason();
    if (muse_bootguard_safe_why() != MUSE_BOOT_WHY_CRASHES && reset != ESP_RST_SW && reset != ESP_RST_POWERON) return;
    board = muse_board_get();
    if (board->init() != ESP_OK || !board->display_start(NULL)) return;
    int64_t since_start_ms = esp_timer_get_time() / 1000;
    if (since_start_ms < MUSE_BOOTGUARD_ENTRY_WINDOW_MS) {   /* a hold that begins sooner doesn't count */
        vTaskDelay(pdMS_TO_TICKS(MUSE_BOOTGUARD_ENTRY_WINDOW_MS - since_start_ms));
    }
    paint("Safe Mode", "Muse, apps and alarms are off.\n\nHold Right for 5 seconds\nto start normally.", NULL, 0, -1);
    board->set_brightness(50);
    vTaskDelay(pdMS_TO_TICKS(2 * 60 * 1000));
}

void charm_recovery(void)
{
    board = muse_board_get();
    if (!board->safe_key()) return;
    vTaskDelay(pdMS_TO_TICKS(80));
    if (!board->safe_key()) return;
    if (board->init() != ESP_OK || !board->display_start(NULL)) muse_restart(MUSE_RESTART_OTHER);
    board->set_brightness(50);
    charm_status_t status;
    charm_status(&status);
    const char *version = esp_app_get_description()->version;
    char detail[120], boot[48], boot_other[48] = "No Other Version";
    int used = snprintf(detail, sizeof(detail), "%s %s", charm_kind(version), version);
    snprintf(boot, sizeof(boot), "Boot %s", charm_name(version, status.other));
    if (*status.other) {
        snprintf(detail + used, sizeof(detail) - used, "\n%s %s", charm_kind(status.other), status.other);
        snprintf(boot_other, sizeof(boot_other), "Boot %s", charm_name(status.other, version));
    }
    const char *items[] = {boot, boot_other, "Device Info",
                           "Reset Options", "USB Recovery", "Power Off"};
    paint("Recovery Menu", detail, items, 6, 0);
    /* Drain the power-on press and the KEY3 hold that opened recovery. */
    do {
        for (int i = 0; i < 15; i++) buttons();
    } while (board->safe_key());
    for (;;) {
        switch (menu("Recovery Menu", detail, items, 6)) {
        case 0:
            muse_restart(MUSE_RESTART_OTHER);
            break;
        case 1:
            if (*status.other && confirm("Switch Version?", "Keeps your data.", "Restart") && !charm_select_other())
                info("That version can't start.");
            break;
        case 2:
            device_info();
            break;
        case 3:
            reset_options();
            break;
        case 4:
            if (confirm("Enter USB Recovery?", "Connect a computer to\ninstall firmware by USB.", "Enter") &&
                !muse_bootguard_usb_recovery()) info("No computer found.\nCheck the cable.");
            break;
        case 5:
            if (board->power_off() != ESP_OK) info("Couldn't power off.");
            break;
        }
    }
}
