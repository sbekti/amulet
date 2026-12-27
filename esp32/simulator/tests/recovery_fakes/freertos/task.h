#pragma once
#include "freertos/FreeRTOS.h"
void vTaskDelay(TickType_t ticks);
TickType_t xTaskGetTickCount(void);
static inline void vTaskSuspend(void *task) { (void)task; }
static inline BaseType_t xTaskCreatePinnedToCore(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority, void *task, int core)
{
    (void)name, (void)stack, (void)priority, (void)task, (void)core;
    run(arg);
    return pdPASS;
}
