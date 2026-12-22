// Script button edges through recovery.c. Stop at restart, before any real reset.
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "charm.h"
#include "esp_app_desc.h"
#include "freertos/task.h"
#include "buttons.inc"

static jmp_buf restart;
static const unsigned *events;
static size_t remaining;
static int64_t ms, key_down_ms;
static int held_reads, previous, prefs, erase, off;
static const esp_app_desc_t app = {.version = "1.0.0"};
const esp_app_desc_t *esp_app_get_description(void) { return &app; }
void charm_status(charm_status_t *out) { *out = (charm_status_t){.previous = "0.9.0"}; }
bool charm_select_previous(void) { previous++; return true; }
bool charm_request_reset(charm_action_t action) {
    assert(action == CHARM_ERASE || action == CHARM_RESET_PREFS);
    if (action == CHARM_ERASE) {
        assert(ms - key_down_ms == 3000);
        erase++;
    }
    else prefs++;
    return true;
}

void vTaskDelay(int ticks) { ms += ticks; }
#define esp_timer_get_time() (ms * 1000)
#define ESP_OK 0
#define muse_restart(reason) longjmp(restart, 1)
#define muse_bootguard_usb_recovery() (abort(), false)
#define device_info() abort()
static bool safe_key(void) { return held_reads-- > 0; }
static unsigned poll_buttons(void) {
    assert(remaining);
    remaining--;
    if (*events & MUSE_BTN_TALK_PRESS) key_down_ms = ms;
    return *events++;
}
static int init(void) { return ESP_OK; }
static bool display_start(void *arg) { return !arg; }
static void set_brightness(int level) { assert(level > 0); }
static int power_off(void) { off++; longjmp(restart, 1); }
static const struct {
    bool (*safe_key)(void);
    unsigned (*poll_buttons)(void);
    int (*init)(void);
    bool (*display_start)(void *);
    void (*set_brightness)(int);
    int (*power_off)(void);
} fake = {safe_key, poll_buttons, init, display_start, set_brightness, power_off}, *board;
#define muse_board_get() (&fake)
static void paint(const char *title, const char *detail, const char *const items[], int count, int selected) {
    assert(title && detail);
    assert(count ? selected >= 0 && selected < count && items[selected] : !items);
}
#include "recovery.inc"

#define DOWN MUSE_BTN_TALK_PRESS
#define UP MUSE_BTN_AUX_PRESS
#define ENTER MUSE_BTN_POWER_PRESS, MUSE_BTN_POWER_RELEASE
#define RESET DOWN, DOWN, DOWN, ENTER
#define FACTORY RESET, UP, ENTER
static void run(const unsigned *keys, size_t count) {
    events = keys;
    remaining = count;
    held_reads = 2;
    ms = 0;
    if (!setjmp(restart)) {
        charm_recovery();
        abort();
    }
    assert(!remaining);
}
// First 15 polls drain startup edges. Each script finishes on Boot Current.
#define RUN(...) do { const unsigned keys[] = {DOWN, ENTER, [15] = __VA_ARGS__, ENTER}; \
                      run(keys, sizeof(keys) / sizeof(*keys)); } while (0)

int main(void) {
    held_reads = 1;
    charm_recovery();
    assert(held_reads == -1 && !remaining);
    RUN(MUSE_BTN_POWER_RELEASE, DOWN, ENTER, ENTER);
    assert(!previous);
    RUN(DOWN, ENTER, DOWN, ENTER);
    assert(previous == 1);
    RUN(RESET, DOWN, ENTER, ENTER);
    assert(!prefs);
    RUN(RESET, DOWN, ENTER, DOWN, ENTER);
    assert(prefs == 1);
    RUN(FACTORY, ENTER);
    assert(!erase);
    // Off 2 minutes after the last press, never sooner: run() checks every poll was used.
    static const unsigned idle[1 + 12000] = {DOWN};
    assert(!off);
    run(idle, sizeof(idle) / sizeof(*idle));
    assert(off == 1);
#if !CONFIG_MUSE_BENCH_IMAGE
    RUN(FACTORY, DOWN, MUSE_BTN_TALK_RELEASE);
    RUN(FACTORY, DOWN, ENTER);
    assert(!erase);
    // Hold through the full deadline, then exit the menu.
    const unsigned hold[] = {FACTORY, DOWN};
    unsigned keys[15 + sizeof(hold) / sizeof(*hold) + 300 + 2] = {0};
    memcpy(keys + 15, hold, sizeof(hold));
    size_t count = sizeof(keys) / sizeof(*keys);
    keys[count - 2] = MUSE_BTN_POWER_PRESS;
    keys[count - 1] = MUSE_BTN_POWER_RELEASE;
    run(keys, count);
    assert(erase == 1);
#endif
    return 0;
}
