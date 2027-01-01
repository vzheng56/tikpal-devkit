/*
 * The PCF85063A's time registers (0x04 seconds .. 0x0A years, BCD) and Unix
 * time, both ways. Plain C (no libc time zone), host-tested in
 * test/test_board.c. The clock keeps UTC.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RTC_REG_CONTROL1 0x00
#define RTC_REG_SECONDS  0x04
#define RTC_TIME_REGS    7          /* seconds, minutes, hours, days, weekdays, months, years */
#define RTC_STOP         0x20       /* Control_1: the clock is halted */
#define RTC_12_24        0x02       /* Control_1: 12-hour mode (Hours: bit 5 PM, 1..12); we keep 24-hour time */
#define RTC_OS           0x80       /* Seconds: the oscillator stopped since the time was set */

/* Control_1 as board_rtc_save() writes it around the time: halted while the
 * time registers are written, then running. 12_24 is cleared in both, so the
 * hours just written are counted as 24-hour time; the other bits (CAP_SEL ...)
 * stay as the chip had them. */
uint8_t rtc_ctl_halted(uint8_t ctl);
uint8_t rtc_ctl_running(uint8_t ctl);
/* False if Control_1 says the time registers cannot be read as our time: the
 * clock is halted, or it counts 12-hour time (24-hour hours would be read
 * from PM hours and the date moved at noon). */
bool rtc_ctl_trusted(uint8_t ctl);

/* False if the registers do not hold a time we can trust (oscillator stopped,
 * nonsense values, before 2026). */
bool rtc_regs_to_unix(const uint8_t r[RTC_TIME_REGS], int64_t *unix_s);
/* 2000..2099 only (two-digit years). */
void rtc_regs_from_unix(int64_t unix_s, uint8_t r[RTC_TIME_REGS]);
