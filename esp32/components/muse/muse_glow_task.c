#include "muse_glow_task.h"

#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "muse_glow.h"
#include "muse_mem.h"

#define STACK 2560
#define STOP -1

static TaskHandle_t s_task;
static SemaphoreHandle_t s_done;
static struct {
    uint8_t *dst;
    int part;
    muse_board_win_t window;
} s_job;

static void glow_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_job.part == STOP) {
            break;
        }
        s_job.window = muse_glow_render(s_job.dst, s_job.part);
        xSemaphoreGive(s_done);
    }
    xSemaphoreGive(s_done);
    vTaskDeleteWithCaps(NULL);
}

static void run(uint8_t *dst, int part)
{
    s_job.dst = dst;
    s_job.part = part;
    xTaskNotifyGive(s_task);
    xSemaphoreTake(s_done, portMAX_DELAY);
}

void muse_glow_task_start(void)
{
    if (!s_done) {
        s_done = xSemaphoreCreateBinary();
    }
    if (s_done && xTaskCreatePinnedToCoreWithCaps(glow_task, "glow", STACK, NULL, MUSE_UI_PRIORITY, &s_task, !MUSE_UI_CORE,
                                                  MUSE_BIG_CAPS) != pdPASS) {
        s_task = NULL;
    }
}

void muse_glow_task_stop(void)
{
    if (s_task) {
        run(NULL, STOP);
        s_task = NULL;
    }
}

muse_board_win_t muse_glow_task_render(uint8_t *dst, int part)
{
    if (!s_task) {
        return muse_glow_render(dst, part);
    }
    run(dst, part);
    return s_job.window;
}
