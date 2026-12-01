#pragma once
#include "FreeRTOS.h"
using StaticQueue_t = int;
using QueueHandle_t = void *;
QueueHandle_t xQueueCreateStatic(unsigned, unsigned, unsigned char *, StaticQueue_t *);
int xQueueSendFromISR(QueueHandle_t, const void *, BaseType_t *);
int xQueueReceive(QueueHandle_t, void *, TickType_t);
int xQueueSendToFront(QueueHandle_t, const void *, TickType_t);
void xQueueReset(QueueHandle_t);
unsigned uxQueueMessagesWaiting(QueueHandle_t);
