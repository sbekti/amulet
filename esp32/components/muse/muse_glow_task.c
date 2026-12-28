#include "muse_glow_task.h"

#include <stdatomic.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "muse_board.h"
#include "muse_glow.h"
#include "muse_mem.h"
#include "muse_mic_ring.h"

#define STACK 2560
#define PERIOD_MS 16
#define PRIORITY (MUSE_UI_PRIORITY - 1)
#define TURNS 4   /* a frame goes to the panel in so many, and LVGL's pictures between them */
#define STOP -1

/* Two tasks: `glow` starts each frame and waits while the panel's task sends it, `glow_paint` draws its parts for that. */
static TaskHandle_t s_glow, s_paint;
static StaticSemaphore_t s_memory[4];
static SemaphoreHandle_t s_state;     /* muse_glow.c's memory */
static SemaphoreHandle_t s_frame;     /* held from a frame's start until the panel has it */
static SemaphoreHandle_t s_painted, s_gone;
static atomic_bool s_run, s_over, s_leave;
static atomic_uint s_frames;
static int s_first;   /* part of this turn */
static struct {
    uint8_t *dst;
    int part;
    muse_board_win_t window;
} s_job;

void muse_glow_task_lock(void)
{
    if (s_state) {
        xSemaphoreTake(s_state, portMAX_DELAY);
    }
}

void muse_glow_task_unlock(void)
{
    if (s_state) {
        xSemaphoreGive(s_state);
    }
}

/* For end(): a task that deletes itself needs memory for that, and ESP-IDF aborts without it. */
static void leave(void)
{
    xSemaphoreGive(s_gone);
    vTaskSuspend(NULL);
}

static void end(TaskHandle_t *task)
{
    xTaskNotifyGive(*task);
    xSemaphoreTake(s_gone, portMAX_DELAY);
    vTaskDeleteWithCaps(*task);
    *task = NULL;
}

static void paint_task(void *arg)
{
    (void)arg;
    while (ulTaskNotifyTake(pdTRUE, portMAX_DELAY) && s_job.part != STOP) {
        muse_glow_task_lock();
        s_job.window = muse_glow_render(s_job.dst, s_job.part);
        muse_glow_task_unlock();
        xSemaphoreGive(s_painted);
    }
    leave();
}

/* On the panel's task. */
static muse_board_win_t paint(uint8_t *dst, int part)
{
    s_job.dst = dst;
    s_job.part = s_first + part;
    xTaskNotifyGive(s_paint);
    xSemaphoreTake(s_painted, portMAX_DELAY);
    return s_job.window;
}

static void draw(void)
{
    muse_glow_task_lock();
    bool kept = muse_glow_kept();
    if (kept) {
        muse_glow_step((uint32_t)(esp_timer_get_time() / 1000), muse_mic_ring_level(), atomic_load(&s_over));
    }
    muse_glow_task_unlock();
    if (kept) {
        for (s_first = 0; s_first < MUSE_GLOW_PARTS; s_first += MUSE_GLOW_PARTS / TURNS) {
            muse_board->draw_parts(MUSE_GLOW_PARTS / TURNS, paint);
        }
        atomic_fetch_add(&s_frames, muse_glow_kept());
    }
}

static void glow_task(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_leave)) {
        if (!atomic_load(&s_run)) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        TickType_t start = xTaskGetTickCount();
        xSemaphoreTake(s_frame, portMAX_DELAY);
        if (atomic_load(&s_run)) {
            draw();
        }
        xSemaphoreGive(s_frame);
        TickType_t took = xTaskGetTickCount() - start;
        vTaskDelay(took < pdMS_TO_TICKS(PERIOD_MS) ? pdMS_TO_TICKS(PERIOD_MS) - took : 1);
    }
    leave();
}

static bool start(TaskFunction_t run, const char *name, TaskHandle_t *task)
{
    if (xTaskCreatePinnedToCoreWithCaps(run, name, STACK, NULL, PRIORITY, task, !MUSE_UI_CORE, MUSE_BIG_CAPS) == pdPASS) {
        return true;
    }
    *task = NULL;
    return false;
}

void muse_glow_task_start(void)
{
    if (!s_state) {
        s_state = xSemaphoreCreateMutexStatic(&s_memory[0]);
        s_frame = xSemaphoreCreateMutexStatic(&s_memory[1]);
        s_painted = xSemaphoreCreateBinaryStatic(&s_memory[2]);
        s_gone = xSemaphoreCreateBinaryStatic(&s_memory[3]);
    }
    atomic_store(&s_leave, false);
    if (muse_board->draw_parts && start(paint_task, "glow_paint", &s_paint) && !start(glow_task, "glow", &s_glow)) {
        muse_glow_task_stop();
    }
}

void muse_glow_task_stop(void)
{
    muse_glow_task_pause();
    if (s_glow) {
        atomic_store(&s_leave, true);
        end(&s_glow);
    }
    if (s_paint) {
        s_job.part = STOP;
        end(&s_paint);
    }
}

bool muse_glow_task_run(bool over)
{
    if (!s_glow || !muse_glow_kept()) {
        return false;
    }
    atomic_store(&s_over, over);
    if (!atomic_exchange(&s_run, true)) {
        xTaskNotifyGive(s_glow);
    }
    return true;
}

void muse_glow_task_pause(void)
{
    if (atomic_exchange(&s_run, false)) {
        xSemaphoreTake(s_frame, portMAX_DELAY);
        xSemaphoreGive(s_frame);
    }
}

uint32_t muse_glow_task_frames(void)
{
    return atomic_exchange(&s_frames, 0);
}
