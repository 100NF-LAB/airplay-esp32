#pragma once
#include "freertos/FreeRTOS.h"
typedef void *TaskHandle_t;
TickType_t xTaskGetTickCount(void);
void vTaskDelayUntil(TickType_t *tick, TickType_t period);
void vTaskDelay(TickType_t ticks);
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                unsigned priority, TaskHandle_t *handle);
void vTaskDelete(void *handle);
