#pragma once
#include "FreeRTOS.h"
typedef struct host_queue *QueueHandle_t;
QueueHandle_t xQueueCreate(unsigned capacity, unsigned item_size);
int xQueueReceive(QueueHandle_t queue, void *item, TickType_t ticks);
int xQueueSend(QueueHandle_t queue, const void *item, TickType_t ticks);
void vQueueDelete(QueueHandle_t queue);
