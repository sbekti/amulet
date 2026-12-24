#pragma once
#include "freertos/FreeRTOS.h"
void vTaskDelay(TickType_t ticks);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task);
