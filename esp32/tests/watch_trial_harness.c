// Exercise app.c's watch verifier without installing a broken image.
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "freertos/task.h"

#define CONFIG_MUSE_WATCH_OTA 1
#define OTA_VERIFY_TIMEOUT_US 3000000
#define ESP_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define stack_monitor_record(task) ((void)0)
#define vTaskDelete(task) ((void)0)

static atomic_bool s_ota_pending_verify;
static int64_t now, ready_at;
static int tasks, marks, rollbacks, restarts;
static bool fail_mark, fail_create, confirmed_during_setup, locked;

static int64_t esp_timer_get_time(void) { return now; }
void vTaskDelay(int ticks) { now += ticks * 1000; }
static bool muse_glue_watch_ready(void) { return now >= ready_at; }
static void esp_restart(void) { restarts++; }
static int esp_ota_mark_app_valid_cancel_rollback(void) { marks++; return fail_mark; }
static void ota_verify_forget(void) {}
static bool operation_gate_take(int timeout, const char *reason) {
    assert(timeout == portMAX_DELAY && reason && !locked);
    if (confirmed_during_setup) s_ota_pending_verify = false;
    locked = true;
    return true;
}
static void operation_gate_give(void) { locked = false; }
static void esp_ota_mark_app_invalid_rollback_and_reboot(void) {
    assert(locked && s_ota_pending_verify);
    rollbacks++;
}
BaseType_t xTaskCreate(TaskFunction_t task, const char *name, unsigned stack, void *arg,
                       unsigned priority, TaskHandle_t *out) {
    assert(name && stack && priority && !out);
    tasks++;
    if (fail_create) return 0;
    task(arg);
    return pdPASS;
}

#include "verify.inc"

int main(void) {
    s_ota_pending_verify = true;
    ready_at = 1000000;
    start_ota_verifier();
    assert(now == ready_at && marks == 1 && !s_ota_pending_verify);

    // A later failure cannot undo confirmation.
    ready_at = INT64_MAX;
    start_ota_verifier();
    assert(tasks == 1 && !rollbacks && !restarts);

    s_ota_pending_verify = true;
    now = 0;
    start_ota_verifier();
    assert(now == OTA_VERIFY_TIMEOUT_US && marks == 1 && rollbacks == 1 && !locked);

    confirmed_during_setup = true;
    start_ota_verifier();
    assert(!s_ota_pending_verify && rollbacks == 1 && !locked);

    s_ota_pending_verify = true;
    confirmed_during_setup = false;
    ready_at = now;
    fail_mark = true;
    start_ota_verifier();
    assert(now == ready_at && marks == 2 && rollbacks == 2 && !locked);

    fail_create = true;
    start_ota_verifier();
    assert(restarts == 1 && s_ota_pending_verify);
    return 0;
}
