// Host tests only (test_catalog_io.c): one task, so the critical section and the mutex do nothing.
#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define pdTRUE 1
