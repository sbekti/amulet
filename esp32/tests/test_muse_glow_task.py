#!/usr/bin/env python3
"""The glow's tasks (components/muse/muse_glow_task.c) with the real glow, on threads: what LVGL's task may do while a frame is
on its way, that nothing is drawn after a pause, that a task never deletes itself, and what happens without a task."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import tsan_run  # noqa: E402
from host_sanitizers import sanitizer_flags  # noqa: E402

MUSE = Path(__file__).resolve().parents[1] / "components/muse"
REAL = "muse_glow.c", "muse_glow.h", "muse_glow_task.c", "muse_glow_task.h", "muse_board_win.h"   # away from the headers faked here

FAKES = {
    "freertos/FreeRTOS.h": r"""
#pragma once
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
typedef struct { pthread_mutex_t lock; pthread_cond_t given; int count; } StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
typedef struct task { pthread_t thread; StaticSemaphore_t notes; void (*run)(void *); } *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef uint32_t TickType_t;
enum { pdFALSE, pdTRUE, pdPASS = 1 };
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) (ms)
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s);
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *s);
int xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait);
int xSemaphoreGive(SemaphoreHandle_t s);
int xTaskCreatePinnedToCoreWithCaps(TaskFunction_t run, const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
void vTaskSuspend(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
TickType_t xTaskGetTickCount(void);
int xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(int clear, TickType_t wait);
""",
    "freertos/semphr.h": "",
    "freertos/task.h": "",
    "freertos/idf_additions.h": "",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
    "muse_mem.h": r"""
#pragma once
#include <stdlib.h>
#define MUSE_BIG_CAPS 0
#define MUSE_UI_CORE 1
#define MUSE_UI_PRIORITY 5
#define heap_caps_malloc(size, caps) malloc(size)
""",
    "muse_mic_ring.h": "#pragma once\nint muse_mic_ring_level(void);\n",
    "muse_board.h": r"""
#pragma once
#include "muse_board_win.h"
typedef struct { void (*draw_parts)(int count, muse_board_win_t (*fill)(uint8_t *dst, int i)); } muse_board_t;
extern const muse_board_t *muse_board;
""",
}

HARNESS = r"""
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "muse_board.h"
#include "muse_glow.h"
#include "muse_glow_task.h"
#include "muse_mem.h"
#include "muse_mic_ring.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static _Thread_local TaskHandle_t t_self;
static atomic_int s_tasks, s_drawing, s_parts;
static int s_tasks_allowed = 1000;

static SemaphoreHandle_t make(StaticSemaphore_t *s, int count)
{
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->given, NULL);
    s->count = count;
    return s;
}
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s) { return make(s, 1); }
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *s) { return make(s, 0); }
int xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
    CHECK(wait == portMAX_DELAY);
    pthread_mutex_lock(&s->lock);
    while (!s->count) pthread_cond_wait(&s->given, &s->lock);
    s->count = 0;
    pthread_mutex_unlock(&s->lock);
    return pdTRUE;
}
int xSemaphoreGive(SemaphoreHandle_t s)
{
    pthread_mutex_lock(&s->lock);
    s->count = 1;
    pthread_cond_signal(&s->given);
    pthread_mutex_unlock(&s->lock);
    return pdTRUE;
}
int xTaskNotifyGive(TaskHandle_t task) { return xSemaphoreGive(&task->notes); }
uint32_t ulTaskNotifyTake(int clear, TickType_t wait) { (void)clear; return (uint32_t)xSemaphoreTake(&t_self->notes, wait); }
static void *run_task(void *arg) { t_self = arg; t_self->run(NULL); CHECK(!"a task returned"); return NULL; }
int xTaskCreatePinnedToCoreWithCaps(TaskFunction_t run, const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps)
{
    (void)name, (void)stack, (void)arg, (void)caps;
    CHECK(core == !MUSE_UI_CORE && priority < MUSE_UI_PRIORITY);
    if (s_tasks >= s_tasks_allowed) return !pdPASS;
    TaskHandle_t t = calloc(1, sizeof(*t));
    make(&t->notes, 0);
    t->run = run;
    s_tasks++;
    *task = t;
    CHECK(!pthread_create(&t->thread, NULL, run_task, t));
    return pdPASS;
}
void vTaskSuspend(TaskHandle_t task) { CHECK(!task); pthread_exit(NULL); }
void vTaskDeleteWithCaps(TaskHandle_t task)
{
    CHECK(task && task != t_self);   /* its own end would need memory */
    pthread_join(task->thread, NULL);
    free(task);
    s_tasks--;
}
void vTaskDelay(TickType_t ticks) { usleep(ticks * 20); }
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
TickType_t xTaskGetTickCount(void) { return (TickType_t)(esp_timer_get_time() / 1000); }
int muse_mic_ring_level(void) { return 128; }

static void draw_parts(int count, muse_board_win_t (*fill)(uint8_t *dst, int i))
{
    static uint16_t part[MUSE_GLOW_PART_BYTES / 2];
    CHECK(!atomic_fetch_add(&s_drawing, 1));
    for (int i = 0; i < count; i++) {
        muse_board_win_t w = fill((uint8_t *)part, i);
        if (!w.w) break;
        CHECK(w.w > 0 && w.w * w.h * 2 <= MUSE_GLOW_PART_BYTES);
        s_parts++;
    }
    atomic_fetch_sub(&s_drawing, 1);
}
static const muse_board_t BOARD = { draw_parts };
const muse_board_t *muse_board = &BOARD;

/* What LVGL's task does as it draws a piece of the edge. */
static void flush(uint16_t color)
{
    static uint16_t band[480 * 16];
    for (int i = 0; i < 480 * 16; i++) band[i] = i % 480 < 100 ? color : 0;
    muse_glow_task_lock();
    muse_glow_keep((uint8_t *)band, 960, 0, 80, 480, 16);
    muse_glow_paint((uint8_t *)band, 960, 0, 80, 480, 16);
    muse_glow_task_unlock();
}

static void quiet(void)
{
    int before = s_parts;
    CHECK(!s_drawing);
    usleep(3000);
    CHECK(s_parts == before);
}

static void frames(int count)
{
    muse_glow_task_frames();
    for (int i = 0, seen = 0; seen < count; i++) {
        CHECK(i < 20000);
        flush((uint16_t)i);
        seen += muse_glow_task_frames();
        usleep(100);
    }
}

int main(void)
{
    muse_glow_task_stop();
    CHECK(!muse_glow_task_run(false));
    for (int round = 0; round < 30; round++) {
        CHECK(muse_glow_start(0, 0));
        muse_glow_task_start();
        CHECK(s_tasks == 2);
        if (round % 3) {   /* else a press too short to talk */
            CHECK(muse_glow_task_run(round & 1));
            if (round % 3 == 1) frames(3);
            muse_glow_task_pause();
            quiet();
            CHECK(muse_glow_task_run(round & 1));
        }
        muse_glow_task_stop();
        CHECK(!s_tasks && !s_drawing);
        muse_glow_stop();
    }

    /* Another picture goes over it: no more frames until LVGL has drawn the edge again. */
    static uint16_t picture[480 * 16];
    CHECK(muse_glow_start(0, 0));
    muse_glow_task_start();
    CHECK(muse_glow_task_run(false));
    frames(2);
    muse_glow_task_lock();   /* as boards/muse_lcd_bands.c does */
    muse_glow_paint_plain((uint8_t *)picture, 960, 0, 0, 480, 16);
    muse_glow_task_unlock();
    usleep(20000);
    quiet();
    CHECK(!muse_glow_task_run(false));
    muse_glow_task_pause();
    muse_glow_forget();
    CHECK(muse_glow_task_run(false));
    frames(2);
    muse_glow_task_stop();

    /* No memory for one of the tasks, or for both: LVGL draws it. */
    for (s_tasks_allowed = 0; s_tasks_allowed < 2; s_tasks_allowed++) {
        muse_glow_task_start();
        CHECK(!muse_glow_task_run(false));
        muse_glow_task_pause();
        muse_glow_task_stop();
        CHECK(!s_tasks);
    }
    muse_glow_stop();
    return 0;
}
"""


class GlowTask(unittest.TestCase):
    def run_with(self, kinds=""):
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in {**{name: (MUSE / name).read_text() for name in REAL}, **FAKES, "test.c": HARNESS}.items():
                path = Path(tmp) / name
                path.parent.mkdir(exist_ok=True)
                path.write_text(text)
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(kinds=kinds),
                            "-I", tmp, *(f"{tmp}/{name}" for name in ("test.c", "muse_glow.c", "muse_glow_task.c")), "-pthread", "-lm",
                            "-o", str(exe)], check=True)
            run = tsan_run.run(self, [str(exe)], timeout=120) if kinds else subprocess.run([str(exe)], capture_output=True, text=True,
                                                                                           timeout=120)
            self.assertEqual(run.returncode, 0, run.stderr[-3000:])

    def test_memory(self):
        self.run_with()

    def test_races(self):
        self.run_with("thread")


if __name__ == "__main__":
    unittest.main()
