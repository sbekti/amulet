/* The Recovery screen, before radios, apps and Muse: for a right button held at power-on, and by itself once the boot guard
 * has seen the charm crash again and again (its SAFE mode). A finger works it, or the side buttons alone. */
#include "charm.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "muse_board.h"
#include "muse_bootguard.h"
#include "muse_charm_ui.h"
#include "muse_input.h"
#include "muse_mem.h"
#include "muse_restart.h"
#include "reset_reason.h"

#define IDLE_MS (2 * 60 * 1000)
#define BRIGHTNESS 50

/* Amber where the charm is lilac: these aren't its usual screens. The buttons are tinted with it. */
#define AMBER 0xffc46b
#define ON_AMBER 0x442b00
#define TINT 0x352a1b
#define TINT_PRESSED 0x4c3e2b

enum { NONE = -1, BACK = -2 };

typedef struct {
    const char *icon, *text, *detail;   /* icon and detail may be NULL */
    enum { TAP, DANGER, HOLD } kind;    /* HOLD: muse_charm_hold_button(), with its own text */
    bool group;                         /* the first of a new group */
    int action;                         /* the first page's: what it does */
} item_t;

static const muse_board_t *board;
/* What Recovery was starting when the charm restarted, so that it doesn't crash there again and again. */
static RTC_NOINIT_ATTR uint32_t s_starting;
enum { IN_BOARD = 0x5ec04e41, IN_SCREEN };
static lv_indev_t *s_touch;       /* NULL: only the buttons work */
static atomic_int s_chosen;       /* by a finger or the middle button: an item's index, BACK or NONE */

static void on_click(lv_event_t *e) { atomic_store(&s_chosen, (int)(intptr_t)lv_event_get_user_data(e)); }
static void on_back(void) { atomic_store(&s_chosen, BACK); }

static int s_hold;   /* the held item's index */
static void on_held(void) { atomic_store(&s_chosen, s_hold); }

static lv_obj_t *paragraph(lv_obj_t *parent, const char *text, uint32_t color)
{
    lv_obj_t *l = muse_charm_label(parent, MUSE_CHARM_BODY, color, text);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static void color_labels(lv_obj_t *parent, uint32_t color)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); i++) {
        lv_obj_t *child = lv_obj_get_child(parent, i);
        if (lv_obj_check_type(child, &lv_label_class)) lv_obj_set_style_text_color(child, lv_color_hex(color), 0);
        else color_labels(child, color);
    }
}

static lv_obj_t *item_row(lv_obj_t *list, const item_t *item, int index)
{
    if (item->kind == HOLD) {
        s_hold = index;
        return muse_charm_hold_button(list, on_held);
    }
    lv_obj_t *row = muse_charm_text_button(list, item->icon, item->text, item->kind == DANGER ? MUSE_CHARM_ERROR : MUSE_CHARM_ON_SURFACE);
    if (item->icon) lv_obj_set_style_text_color(lv_obj_get_child(row, 0), lv_color_hex(AMBER), 0);
    if (item->detail) {   /* under the text, in a column with it */
        lv_obj_t *text = lv_obj_get_child(row, -1), *column = lv_obj_create(row);
        lv_obj_remove_style_all(column);
        lv_obj_remove_flag(column, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_grow(column, 1);
        lv_obj_set_height(column, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(column, 2, 0);
        lv_obj_set_parent(text, column);
        lv_obj_set_flex_grow(text, 0);
        muse_charm_label(column, MUSE_CHARM_SECONDARY, MUSE_CHARM_ON_SURFACE_VARIANT, item->detail);
    }
    lv_obj_add_event_cb(row, on_click, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    return row;
}

/* The page again, with the buttons on the item FOCUS. Returns that item's row. Under the display's lock. */
static lv_obj_t *paint(const char *title, const char *detail, const item_t *items, int count, int focus, const char *note)
{
    lv_obj_t *screen = lv_screen_active(), *focused = NULL;
    lv_obj_clean(screen);
    lv_obj_t *page = lv_obj_create(screen);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    muse_charm_on_swipe_right(page, on_back);
    lv_obj_t *list = muse_charm_column(page), *header = muse_charm_header(list, title);
    muse_charm_scroll_indicator(list, true);
    if (detail) paragraph(header, detail, MUSE_CHARM_ON_SURFACE_VARIANT);
    for (int i = 0; i < count; i++) {
        lv_obj_t *row = item_row(list, &items[i], i);
        lv_obj_set_style_bg_color(row, lv_color_hex(i == focus ? AMBER : TINT), 0);
        lv_obj_set_style_bg_color(row, i == focus ? lv_color_darken(lv_color_hex(AMBER), LV_OPA_20) : lv_color_hex(TINT_PRESSED), LV_STATE_PRESSED);
        if (items[i].group) muse_charm_group(row);
        if (i == focus) focused = row;
    }
    if (note) paragraph(list, note, MUSE_CHARM_OUTLINE);
    else lv_obj_set_style_pad_bottom(list, muse_charm_px(12), 0);   /* a dialog fits its screen: nothing to scroll */
    if (focused) {
        color_labels(focused, ON_AMBER);
        lv_obj_update_layout(page);
        lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
    }
    return focused;
}

/* Every page waits on this. After 2 minutes without a finger or a button the charm powers off. If it can't, on a cable, the
 * screen is dark and it tries again later. What wakes the screen does nothing else. */
static unsigned buttons(void)
{
    static TickType_t off_at;   /* 0: the screen is on */
    vTaskDelay(pdMS_TO_TICKS(10));
    unsigned edges = board->poll_buttons();
    if (!board->display_lock(-1)) return 0;
    if (edges) lv_display_trigger_activity(NULL);
    bool idle = lv_display_get_inactive_time(NULL) >= IDLE_MS, wakes = !idle && off_at;
    if (wakes) {
        if (s_touch) lv_indev_wait_release(s_touch);
        atomic_store(&s_chosen, NONE);
    }
    board->display_unlock();
    if (idle) {
        if (!off_at || (int32_t)(xTaskGetTickCount() - off_at) >= (int32_t)pdMS_TO_TICKS(IDLE_MS)) {
            off_at = xTaskGetTickCount() | 1;
            board->set_brightness(0);
            board->power_off();
        }
    } else if (wakes) {
        off_at = 0;
        board->set_brightness(BRIGHTNESS);
        return 0;
    }
    return edges;
}

/* Shows a page until an item is chosen: its index, or BACK. The middle button is a finger on the focused item. */
static int menu(const char *title, const char *detail, const item_t *items, int count, int focus, const char *note)
{
    lv_obj_t *row = NULL;
    bool moved = true, down = false;
    for (;;) {
        unsigned edges = moved ? 0 : buttons();
        if (edges & MUSE_BTN_AUX_PRESS) return BACK;
        if (edges & MUSE_BTN_TALK_PRESS && count) {
            focus = (focus + 1) % count;
            moved = true;
        }
        if (!board->display_lock(-1)) continue;
        if (moved) {
            row = paint(title, detail, items, count, focus, note);
            atomic_store(&s_chosen, NONE);   /* a finger may just have chosen on the page before */
            moved = down = false;
        }
        if (edges & MUSE_BTN_POWER_PRESS && row) {
            down = true;
            lv_obj_send_event(row, LV_EVENT_PRESSED, NULL);
        }
        if (down) lv_obj_send_event(row, LV_EVENT_PRESSING, NULL);
        if (down && edges & MUSE_BTN_POWER_RELEASE) {
            down = false;
            lv_obj_send_event(row, LV_EVENT_RELEASED, NULL);
            lv_obj_send_event(row, LV_EVENT_CLICKED, NULL);
        }
        board->display_unlock();
        int chosen = atomic_load(&s_chosen);
        if (chosen != NONE) return chosen;
    }
}

static void info(const char *detail)
{
    const item_t items[] = { { .text = "OK" } };
    menu("Recovery", detail, items, 1, 0, NULL);
}

static bool confirm(const char *question, const char *detail, const char *action)
{
    const item_t items[] = { { .text = action }, { .text = "Cancel" } };
    return menu(question, detail, items, 2, 0, NULL) == 0;
}

static void device_info(const char *other)
{
    muse_power_t power = { .battery_pct = -1 };
    board->read_power(&power);
    const esp_app_desc_t *app = esp_app_get_description();
    esp_ota_img_states_t state;
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    bool failed = !*other && slot && esp_ota_get_state_partition(slot, &state) == ESP_OK &&
                  (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID);
    char text[240], battery[12] = "unknown";
    if (power.battery_pct >= 0) snprintf(battery, sizeof(battery), "%d%%", power.battery_pct);
    snprintf(text, sizeof(text), "%s %s\nBuild %02x%02x%02x%02x in %s\nOther: %s\nBattery: %s\nLast restart: %s",
             charm_kind(app->version), app->version, app->app_elf_sha256[0], app->app_elf_sha256[1], app->app_elf_sha256[2],
             app->app_elf_sha256[3], esp_ota_get_running_partition()->label, *other ? other : failed ? "didn't start" : "none",
             battery, reset_reason_name(esp_reset_reason()));
    const item_t items[] = { { .text = "OK" } };
    menu("Device Info", text, items, 1, 0, NULL);
}

/* As in Settings > System. */
static void reset_options(void)
{
    const item_t items[] = { { .text = "Reset Preferences" }, { .text = "Factory Reset", .kind = DANGER } };
    int choice = menu("Reset Options", NULL, items, 2, NONE, NULL);
    if (choice == 0) {
        const item_t answers[] = { { .text = "Reset", .kind = DANGER }, { .text = "Cancel" } };
        if (menu("Reset Preferences?", "Restores defaults. Keeps accounts, passcode, saved networks, apps and files.",
                 answers, 2, NONE, NULL) == 0 && !charm_request_reset(CHARM_RESET_PREFS)) info("Couldn't start the reset.");
    } else if (choice == 1) {
        const item_t answers[] = { { .text = "Cancel" }, { .kind = HOLD } };
        if (menu("Erase This Charm?", "Erases your data, SDK token and the other version.",
                 answers, 2, NONE, NULL) == 1 && !charm_request_reset(CHARM_ERASE)) info("Couldn't start the reset.");
    }
}

/* A display that fails or crashes: a computer may help. Else off, for the battery's sake. */
static void __attribute__((noreturn)) without_display(void)
{
    for (;;) {
        ESP_LOGE("link.charm", "Recovery has no display");
        muse_bootguard_usb_recovery();
        board->power_off();
        vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
    }
}

static void recovery_task(void *arg)
{
    bool by_itself = muse_bootguard_mode() == MUSE_BOOT_SAFE;
    uint32_t crashed = by_itself && esp_reset_reason() != ESP_RST_POWERON ? s_starting : 0;
    s_starting = IN_BOARD;
    bool works = crashed != IN_BOARD && board->init() == ESP_OK;
    s_starting = IN_SCREEN;
    works = works && crashed != IN_SCREEN && board->display_start(&s_touch);
    if (!works) {
        s_starting = 0;
        if (by_itself) without_display();
        muse_restart(MUSE_RESTART_OTHER);
    }
    muse_board = board;   /* for the shared parts' sizes */
    muse_input_safe_console_start();
    board->set_brightness(BRIGHTNESS);

    charm_status_t status;
    charm_status(&status);
    const char *version = esp_app_get_description()->version, *other = status.other;
    char start_detail[48], other_text[48];
    snprintf(start_detail, sizeof(start_detail), "%s %s", charm_kind(version), version);
    snprintf(other_text, sizeof(other_text), "Switch to %s", charm_name(other, version));
    enum { START, OTHER, RESET, USB, INFO, OFF };
    const item_t start = { MUSE_CHARM_ICON_PLAY_ARROW, "Start Normally", start_detail, TAP, false, START };
    const item_t change = { MUSE_CHARM_ICON_REPEAT, other_text, other, TAP, false, OTHER };
    item_t items[6];
    int count = 0;
    /* The best way out first: a stable version, if this one isn't and failed. */
    bool other_first = by_itself && !strcmp(charm_kind(version), "Dev") && !strcmp(charm_kind(other), "Stable");
    if (*other && other_first) items[count++] = change;
    items[count++] = start;
    if (*other && !other_first) items[count++] = change;
    items[count++] = (item_t){ MUSE_CHARM_ICON_RESTART_ALT, "Reset Options", NULL, TAP, true, RESET };
    items[count++] = (item_t){ MUSE_CHARM_ICON_DOWNLOAD, "USB Recovery", NULL, TAP, false, USB };
    items[count++] = (item_t){ MUSE_CHARM_ICON_INFO, "Device Info", NULL, TAP, false, INFO };
    items[count++] = (item_t){ MUSE_CHARM_ICON_POWER_SETTINGS_NEW, "Power Off", NULL, TAP, true, OFF };

    /* Drain the power-on press and the KEY3 hold that opened recovery. */
    if (board->display_lock(-1)) {
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
        paint("Recovery", NULL, NULL, 0, NONE, NULL);
        board->display_unlock();
    }
    do {
        for (int i = 0; i < 15; i++) buttons();
    } while (board->safe_key());
    for (;;) {
        int choice = menu("Recovery", by_itself ? "The charm kept restarting. Nothing was erased." : NULL, items, count, 0,
                          "Buttons: Right is next, Middle chooses, Left goes back.");
        s_starting = 0;   /* the page worked */
        if (choice == BACK) continue;
        switch (items[choice].action) {
        case START:
            if (!muse_bootguard_leave_safe("Recovery")) muse_restart(MUSE_RESTART_OTHER);
            break;
        case OTHER: {
            char detail[64];
            snprintf(detail, sizeof(detail), "%s %s\nKeeps your data.", charm_kind(other), other);
            if (!confirm("Switch Version?", detail, "Restart")) break;
            muse_bootguard_reenable();   /* the other one starts with a clean count */
            if (!charm_select_other()) info("That version can't start.");
            break;
        }
        case RESET:
            reset_options();
            break;
        case USB:
            if (confirm("USB Recovery?", "Connect a computer to install firmware by USB.", "Continue") &&
                !muse_bootguard_usb_recovery()) info("No computer found. Check the cable.");
            break;
        case INFO:
            device_info(other);
            break;
        case OFF:
            if (board->power_off() != ESP_OK) info("Couldn't power off.");
            break;
        }
    }
}

void charm_recovery(void)
{
    board = muse_board_get();
    if (muse_bootguard_mode() != MUSE_BOOT_SAFE) {
        s_starting = 0;
        if (!board->safe_key()) return;
        vTaskDelay(pdMS_TO_TICKS(80));
        if (!board->safe_key()) return;
    }
    /* On the screen's core, as its SPI interrupt has to be. It only ends in a restart, or off. */
    if (xTaskCreatePinnedToCore(recovery_task, "recovery", 8192, NULL, 5, NULL, MUSE_UI_CORE) != pdPASS) muse_restart(MUSE_RESTART_OTHER);
    vTaskSuspend(NULL);
}
