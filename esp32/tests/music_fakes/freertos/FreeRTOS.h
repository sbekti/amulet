/* The player's FreeRTOS calls over pthreads. */
#pragma once
#include <pthread.h>
#include <stdint.h>
typedef pthread_mutex_t StaticSemaphore_t, *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef uint32_t TickType_t;
#define portMAX_DELAY UINT32_MAX
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define pdTRUE 1
#define pdPASS 1
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *memory);
int xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait);
int xSemaphoreGive(SemaphoreHandle_t lock);
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
void xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(int clear, TickType_t wait);
