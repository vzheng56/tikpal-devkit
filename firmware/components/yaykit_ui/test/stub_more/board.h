// Host tests only: the round screen's size, and no timing of its driver.
#pragma once
#include <stdint.h>
#define BOARD_LCD_H_RES 466
#define BOARD_LCD_V_RES 466
static inline void board_lcd_timing_get(int64_t *bitmap_us, uint32_t *bands) { *bitmap_us = 0, (void)bands; }
