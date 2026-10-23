#pragma once
#include "FreeRTOS.h"
typedef void *SemaphoreHandle_t;
static inline void *xSemaphoreCreateMutex(void) { return (void *)1; }
static inline int xSemaphoreTake(void *semaphore, TickType_t ticks) { (void)semaphore; (void)ticks; return 1; }
static inline int xSemaphoreGive(void *semaphore) { (void)semaphore; return 1; }
static inline void vSemaphoreDelete(void *semaphore) { (void)semaphore; }
