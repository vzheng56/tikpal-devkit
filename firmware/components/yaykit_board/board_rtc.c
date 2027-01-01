#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "rtc_regs.h"

static const char *TAG = "clock";

#define RTC_ADDR 0x51

static i2c_master_dev_handle_t s_dev;
static bool                    s_restored;

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, n, 50);
}

static esp_err_t wr(uint8_t reg, const uint8_t *buf, size_t n)
{
    uint8_t b[1 + RTC_TIME_REGS];
    b[0] = reg;
    memcpy(b + 1, buf, n);
    return i2c_master_transmit(s_dev, b, n + 1, 50);
}

void board_rtc_init(void)
{
    const i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = RTC_ADDR, .scl_speed_hz = 100000 };
    if (i2c_master_bus_add_device(board_i2c(), &cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
        return;
    }
    uint8_t ctl = 0, r[RTC_TIME_REGS];
    int64_t t   = 0;
    if (rd(RTC_REG_CONTROL1, &ctl, 1) != ESP_OK || rd(RTC_REG_SECONDS, r, sizeof(r)) != ESP_OK) {
        ESP_LOGW(TAG, "clock chip not answering");
        return;
    }
    /* One line every start, a release's too, with Control_1 as read: a chip counting 12-hour time shows here. Nothing
     * is written: the next board_rtc_save() (hello.ok) sets Control_1 and the time together. */
    if (!rtc_ctl_trusted(ctl) || !rtc_regs_to_unix(r, &t)) {
        ESP_LOGI(TAG, "no stored time (%s, control_1=0x%02x): waiting for the network",
                 ctl & RTC_STOP ? "stopped" : ctl & RTC_12_24 ? "12-hour mode" : "never set or lost", ctl);
        return;
    }
    const struct timeval tv = { .tv_sec = (time_t)t };
    settimeofday(&tv, NULL);
    s_restored = true;
    ESP_LOGI(TAG, "time restored from the clock chip: %lld (control_1=0x%02x)", (long long)t, ctl);
}

void board_rtc_save(void)
{
    if (!s_dev) return;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    uint8_t r[RTC_TIME_REGS], ctl = 0;
    if (rd(RTC_REG_CONTROL1, &ctl, 1) != ESP_OK) return;
    rtc_regs_from_unix((int64_t)tv.tv_sec, r);
    /* halt, set, run: the chip restarts its second from 0 when STOP is cleared; 24-hour time from the halt on (a
     * chip left in 12-hour mode would count our hours as PM ones) */
    const uint8_t halted = rtc_ctl_halted(ctl), running = rtc_ctl_running(ctl);
    if (wr(RTC_REG_CONTROL1, &halted, 1) != ESP_OK || wr(RTC_REG_SECONDS, r, sizeof(r)) != ESP_OK ||
        wr(RTC_REG_CONTROL1, &running, 1) != ESP_OK) {
        ESP_LOGW(TAG, "could not set the clock chip");
        return;
    }
    ESP_LOGI(TAG, "clock chip set");
}

bool board_rtc_restored(void)
{
    return s_restored;
}

#if CONFIG_YAY_DEV
#include "board_rtc_dev.h"

esp_err_t board_rtc_dev_read(uint8_t *ctl, uint8_t regs[RTC_TIME_REGS])
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    esp_err_t e = rd(RTC_REG_CONTROL1, ctl, 1);
    return e == ESP_OK ? rd(RTC_REG_SECONDS, regs, RTC_TIME_REGS) : e;
}

esp_err_t board_rtc_dev_write(uint8_t ctl, const uint8_t regs[RTC_TIME_REGS])
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    const uint8_t halted = ctl | RTC_STOP;
    esp_err_t e = wr(RTC_REG_CONTROL1, &halted, 1);
    if (e == ESP_OK) e = wr(RTC_REG_SECONDS, regs, RTC_TIME_REGS);
    if (e == ESP_OK) e = wr(RTC_REG_CONTROL1, &ctl, 1);
    return e;
}
#endif
