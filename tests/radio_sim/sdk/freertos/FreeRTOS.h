#pragma once
#include <stddef.h>
using portMUX_TYPE = int;
using BaseType_t = int;
using TickType_t = unsigned int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define pdFALSE 0
#define pdTRUE 1
#define portMAX_DELAY ((TickType_t)-1)
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define portENTER_CRITICAL(lock) (void)(lock)
#define portEXIT_CRITICAL(lock) (void)(lock)
#define portENTER_CRITICAL_ISR(lock) (void)(lock)
#define portEXIT_CRITICAL_ISR(lock) (void)(lock)
#define portYIELD_FROM_ISR() ((void)0)
