#pragma once
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
void vTaskDelay(TickType_t ticks);
static inline void vTaskDelete(void *task) { (void)task; }
static inline int xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                              void *argument, unsigned priority, TaskHandle_t *handle) {
  (void)task; (void)name; (void)stack; (void)argument; (void)priority;
  if (handle) *handle = (void *)1;
  return 1;
}
static inline int xTaskCreatePinnedToCore(void (*task)(void *), const char *name, unsigned stack,
                              void *argument, unsigned priority, TaskHandle_t *handle, int core) {
  (void)core; return xTaskCreate(task, name, stack, argument, priority, handle);
}
