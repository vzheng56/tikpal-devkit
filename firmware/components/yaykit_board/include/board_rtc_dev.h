/* The clock chip's registers as they are, for a bench (development builds only: CONFIG_YAY_DEV; the main firmware's
 * `yay rtc`). With them a chip counting 12-hour time is made again on purpose, as one found in the field (#2883
 * 7469572738), and what board_rtc_init() and board_rtc_save() then do is seen. */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Control_1 (0x00) and the seven time registers (0x04 seconds .. 0x0A years), raw. ESP_ERR_INVALID_STATE before
 * board_rtc_init() found the chip. */
esp_err_t board_rtc_dev_read(uint8_t *ctl, uint8_t regs[7]);
/* Writes Control_1 as `ctl` with STOP, the seven registers as given, then Control_1 as `ctl`: the registers are taken
 * as they are, in whatever mode `ctl` says (12_24 set: Hours bit 5 is PM). No check. */
esp_err_t board_rtc_dev_write(uint8_t ctl, const uint8_t regs[7]);

#ifdef __cplusplus
}
#endif
