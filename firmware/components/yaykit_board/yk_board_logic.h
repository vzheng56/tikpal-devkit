// Pure C parts of yaykit_board, host tested with test/run.sh (no ESP-IDF needed).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The panel controller wants every update to start on an even and end on an odd pixel, in both directions.
void yk_board_round_area(int32_t *x1, int32_t *y1, int32_t *x2, int32_t *y2);

// Reads a CST820 report (registers 0x01..0x06: gesture, finger count, x hi/lo, y hi/lo). With a finger down it
// writes the point, clamped to width x height, and returns true; otherwise it leaves the point and returns false.
bool yk_board_touch_point(const uint8_t report[6], int32_t width, int32_t height, int32_t *x, int32_t *y);

// Sample rates the shared I2S port runs at. Both directions use MCLK = 256 x fs, which ES8311 and ES7210
// take at 16 kHz (speech, ESP-SR) and 24 kHz (the default the current apps were tuned at).
bool yk_board_audio_rate_ok(uint32_t hz);

// The battery (SW6106, I2C 0x3C, read-only): registers 0x14 (low byte) and 0x15 (low nibble = the top 4 bits) are a
// 12-bit ADC value at 1.2 mV a step (tikpal-firmware docs/硬件信息参考.md 5.8, checked against the factory firmware's
// own log: raw 3344 = 4012.8 mV).
int yk_board_battery_mv(uint8_t reg14, uint8_t reg15);
// A rough level from the voltage, 0..100. The cell is a high-voltage one (LiHV: 3.85 V nominal, charged to 4.4 V; the
// factory, 11-24). What the screen calls empty and full is the factory's of 11-26: the regulator takes the cell down to
// 3V3, so 3.45 V is 0 %; the charge ends at about 4.3 V and not always the same, so 4.20 V and up is 100 % (the cell's
// 4.4 V would leave a full one at 90-odd). Between them, from 3.60 to 3.88 V, the bench's discharge of 11-27 (one device
// at rest, 9 h 46 min from full to its power-off, the time taken as the charge, on the 4.20 V = 100 % scale:
// docs/delivery/battery-data, tools/battery_curve.py): 2 % at 3.55 V, 5 % 3.61 V, 10 % 3.64 V, 15 % 3.675 V, 20 %
// 3.71 V, 61 % 3.88 V; over 3.88 V the 11-26 points (0.3's curve stretched over the two ends), within 2 of it. Rough:
// one device, at rest; the voltage reads high while charging (YK_BOARD_CHARGE_RISE_MV).
#define YK_BOARD_BATT_EMPTY_MV 3450   // 0 %
#define YK_BOARD_BATT_FLOOR_MV 3550   // the deep sleep never below it (项目总策划 11-26): the curve's YK_BOARD_BATT_FLOOR_PCT
#define YK_BOARD_BATT_FLOOR_PCT 2     // ... so a sleep at this percent or more is at 3.55 V or more (yay_power.h asserts it)
int yk_board_battery_percent(int mv);
// Whether a voltage from those registers is the battery's: they read 0 while the device runs on its battery (first
// end-to-end test, 2026-10-19: 0 mV unplugged, 4.39–4.43 V on USB), so the level is known only on USB for now.
bool yk_board_battery_known(int mv);

// The battery from the ESP32's ADC (P20): V_BAT through 100k + 100k on GPIO17, USB 5 V through 200k + 200k on GPIO18
// (reference schematic). The ADC reads millivolts at the pin (calibrated, 12 dB attenuation: up to ~3.1 V).
int yk_board_vbat_mv(int pin_mv);
// External power: the USB pin reads about 2.5 V with 5 V present, ~0 without (threshold 1.6 V = 3.2 V on the bus).
bool yk_board_vbus_present(int pin_mv);

// The ADC's cell voltage calibrated against the SW6106's own (Yay 0.3): the new board 455d read 165 mV low (3.8 %, the
// same ratio at every reading), the old ones within 3–15 mV; GPIO17's divider, likely, unit by unit. The ratio
// k = chip / ADC, in YK_BOARD_CAL_ONE parts, is taken while plugged in with the chip answering and the charge current at
// most YK_BOARD_CAL_MAX_MA (full, or the last of the constant-voltage stage: little drop between where the two read),
// both readings within YK_BOARD_CAL_LO_MV..HI_MV: YK_BOARD_CAL_SAMPLES of them, at least YK_BOARD_CAL_GAP_MS apart (so
// over 2 minutes), their median. A k outside YK_BOARD_CAL_MIN..MAX is not used. Once a plugging (unplugging starts
// again). Every ADC reading of the cell is then multiplied by it, plugged in or not; never calibrated: k = 1, as before.
#define YK_BOARD_CAL_ONE 10000
#define YK_BOARD_CAL_MIN 9200
#define YK_BOARD_CAL_MAX 10800
#define YK_BOARD_CAL_SAMPLES 8
#define YK_BOARD_CAL_GAP_MS 17143          // 2 minutes over the 7 gaps between 8 samples
#define YK_BOARD_CAL_MAX_MA 100
#define YK_BOARD_CAL_LO_MV 3300
#define YK_BOARD_CAL_HI_MV 4500
#define YK_BOARD_CAL_WRITE_PERMILLE 3      // stored again only when 0.3 % off the one kept: flash written seldom
typedef enum { YK_BOARD_CAL_NONE, YK_BOARD_CAL_READY, YK_BOARD_CAL_OUT_OF_RANGE } yk_board_cal_result_t;
typedef struct {
    bool usb, done;  // done: this plugging gave its k (or one out of range): nothing more until unplugged
    int n;
    int ratio[YK_BOARD_CAL_SAMPLES];  // chip / ADC, in YK_BOARD_CAL_ONE parts
    int64_t last_ms;
} yk_board_cal_t;
// One reading (now, USB present, the chip's mV and its charge current, -1 not read, and the ADC's mV uncalibrated):
// READY with *k once the samples are in, OUT_OF_RANGE (*k the median) when it is not believable; NONE meanwhile.
yk_board_cal_result_t yk_board_cal_feed(yk_board_cal_t *c, int64_t now_ms, bool usb, int chip_mv, int charge_ma,
                                        int adc_mv, int *k);
bool yk_board_cal_k_ok(int k);
// A new k worth writing over the one kept (`stored`, YK_BOARD_CAL_ONE when none): at least 0.3 % off it.
bool yk_board_cal_should_write(int stored, int k);
// The ADC's mV with k applied (rounded).
int yk_board_cal_apply(int mv, int k);
// The level while charging: the cell reads higher under charge current, so the rise is taken off and the level stays
// below 100 until the charger stops (full: no rise, the resting curve says 100).
// The rise (Yay 0.3.5, BOSS-2 12-08; yk_board_charge_rise_mv): the charge current the SW6106 measures times
// YK_BOARD_CHARGE_MOHM, at most YK_BOARD_CHARGE_RISE_MAX_MV. Measured 12-08 on two devices plugged in (#2883
// 7507618815): at rest 4096/4138 mV, charging at 435/392 mA 4300/4332 mV by the ADC: 0.47 and 0.49 Ω, the board's path
// and the cell together; the chip's own reading 0.52/0.54 Ω. With the current not read (the chip not answering, or not
// yet: it starts charging some seconds after the plugging), 0 for the first YK_BOARD_RISE_WAIT_MS after the plugging or
// the start (the reading at the start is the cell at rest, no current yet: 4098 against 4096 at rest), and
// YK_BOARD_CHARGE_RISE_MV after it. That fixed 120 was all of it before 0.3.5: a device woken or started plugged in
// took 120 off a reading with no rise in it and showed about 12 less (三号机 12-08: 87 % at rest, 75 % plugged in), and
// once charging, 120 was short of the 190–200 there (the middle of a charge showed high).
#define YK_BOARD_CHARGE_RISE_MV 120       // the current not read past YK_BOARD_RISE_WAIT_MS (and yk_board_battery_level)
#define YK_BOARD_CHARGE_MOHM 480          // mΩ: the rise is charge_ma x this / 1000
#define YK_BOARD_CHARGE_RISE_MAX_MV 330   // a current read wrong (over about 690 mA) takes no more off
#define YK_BOARD_RISE_WAIT_MS 60000       // plugged in or started this long without the current: the fixed rise
int yk_board_charge_rise_mv(int charge_ma, int64_t plugged_ms);
// The level with the fixed rise (YK_BOARD_CHARGE_RISE_MV) while charging; yk_board_batt_feed's own takes the current's.
int yk_board_battery_level(int mv, bool charging);
// Full while on USB, guessed from the voltage when the chip does not answer: 4.20 V and up, the curve's 100 % (the
// factory 11-26; YK_BOARD_BATT_FULL_MV). 4.30 V in 0.3 before it, 4.15 V before 0.3 (a 4.2 V cell).
#define YK_BOARD_BATT_TOP_MV 4200
bool yk_board_battery_full(int mv);
// The cell's full voltage, the SW6106's 0x3B setting it must have (BSET 30 kΩ to ground): another one at start is
// warned of, as a board or a cell that was changed without anyone noticing (the table here is this cell's).
#define YK_BOARD_CELL_FULL_MV 4400

// What the round screen says about the battery (docs/delivery/2026-10-31-battery-display.md 4): charging and full as
// the SW6106 says (register 0x11, bit 4: its charger on), the number smoothed. Fed every reading by board_battery().
#define YK_SW6106_SYS_CHARGING 0x10    // 0x11 bit 4: the charger is on
#define YK_BOARD_BATT_AVG 4             // readings averaged (each already 8 ADC reads), started again on plugging
#define YK_BOARD_BATT_STEP_MS 9500      // the number moves at most 1 a reading, and not again within 10 s (0.5 s slack)
#define YK_BOARD_BATT_GRACE_MS 60000    // just plugged in: the chip may not have started yet, taken as charging
#define YK_BOARD_BATT_STOP_MS 60000     // the charger off below the top this long: stopped
// The charger off with the reading or the average at or above this: full, and the curve's 100 % (yk_board_logic.c's
// last point is this): a charge that ended anywhere over it shows 100, never stuck under it (the factory 11-26: the end
// is about 4.3 V, not always the same; 455d read 4368 full). Under it with the charger off: stopped. 4250 in 0.3 before
// the factory's word, 4100 before 0.3 (a 4.2 V cell).
#define YK_BOARD_BATT_FULL_MV 4200
// 「电量很低，正在充电」 (`low`, no number): charging, and the number's own reckoning (the average, the charging rise
// taken off) on the table's 0 % (under 1 %: 3.50 V and under, the table's 0..1 % step being 3.45-3.50 V). So charging
// never shows 0 %: under 1 % the words, from 1 % the number (固件总策划 11-26; before it, the raw average under 3.30 V,
// which left the raw 3.30-3.57 V showing 0 %).
// 「电池可能有问题」 (the fault, NO_RISE): the raw average still under YK_BOARD_BATT_FAULT_MV after
// YK_BOARD_BATT_NO_RISE_MS plugged in. About the cell, not the table: a good cell charging 30 minutes reads well over
// 3.3 V with the charging rise on it, and a higher line would be told on a computer's small USB current, where the
// words would frighten for nothing. Kept at 3.30 V when the table's 0 % went to 3.45 V (固件总策划 11-26).
#define YK_BOARD_BATT_FAULT_MV 3300
// Full while still charging (项目总策划 11-26, from the factory's word that 4.2 V is full): the chip answering and
// charging, plugged in past the grace, and this reading and the average both at or over YK_BOARD_BATT_FULL_MV with the
// charging rise taken off, without a break for YK_BOARD_BATT_TOP_HOLD_MS: full, as if the chip had said so (kept until
// unplugged; the number goes up 1 a reading to 100, the report says full). The charge's constant-voltage stage holds the
// cell there a long while: without this it read 99 until the chip stopped (truly at about 80-odd %). A reading under it
// starts the count again; one alone over it (a spike: the average still under) does not start it. Never when the chip
// does not answer (unknown is never full).
#define YK_BOARD_BATT_TOP_HOLD_MS 60000
#define YK_BOARD_BATT_NO_RISE_MS 1800000 // plugged in 30 min, still under YK_BOARD_BATT_FAULT_MV: may be faulty
typedef enum {
    YK_BOARD_BATT_DISCHARGING,  // on the battery
    YK_BOARD_BATT_CHARGING,     // plugged in, the chip charging (or the first minute, before it starts)
    YK_BOARD_BATT_FULL,         // plugged in, the chip stopped at the top: kept until unplugged (its top-ups too)
    YK_BOARD_BATT_STOPPED,      // plugged in, the chip stopped below the top for over a minute
    YK_BOARD_BATT_UNKNOWN,      // plugged in, the chip did not answer: charging guessed from the voltage, never full
} yk_board_batt_state_t;
typedef enum { YK_BOARD_BATT_FAULT_NONE, YK_BOARD_BATT_FAULT_NO_RISE } yk_board_batt_fault_t;
typedef struct {
    // From the last reading.
    int avg_mv;     // the average the number and the states use
    int level;      // this reading straight from the voltage, not smoothed or capped: the battery guards use it
    int percent;    // the number on the screen: smoothed, 99 at most until full
    yk_board_batt_state_t state;
    bool charging;  // the chip charging (guessed when it did not answer)
    bool low;       // charging, the number's reckoning on the table's 0 %: 「电量很低，正在充电」
    yk_board_batt_fault_t fault;  // stays until unplugged: told once a plugging
    // Kept between readings.
    bool started, usb;
    int ring[YK_BOARD_BATT_AVG], count, next;
    int rest[YK_BOARD_BATT_AVG];  // each reading with its own charging rise taken off (0.3.5)
    int rest_mv;    // their average: what the number reads while charging
    int rise_mv;    // the rise taken off the last reading (yk_board_charge_rise_mv; 0 on the battery)
    int64_t step_ms, plug_ms, off_ms;  // off_ms: since when the charger is off, -1 while on
    bool full;
    bool top_held;      // charging at the top (YK_BOARD_BATT_TOP_HOLD_MS's count) since top_ms
    int64_t top_ms;
} yk_board_batt_t;
// One reading: now (monotonic ms), the cell's voltage (ADC, mV), USB present, SW6106 0x11 (-1 when it did not
// answer) and the charge current it measures (mA, -1 not read; 0.3.5). The first reading after start is taken as it is;
// after that the number moves 1 at most a reading (10 s apart), only up while plugged in and only down on the battery,
// so plugging or unplugging never makes it jump.
void yk_board_batt_feed(yk_board_batt_t *b, int64_t now_ms, int mv, bool usb, int sys, int charge_ma);
// The status report's words (contract statusReport.battery.state / fault): "discharging", "charging", "full",
// "stopped", "unknown"; "no_rise", NULL for no fault.
const char *yk_board_batt_state_name(yk_board_batt_state_t state);
const char *yk_board_batt_fault_name(yk_board_batt_fault_t fault);
// The charge current the SW6106 measures, mA: ((0x18[3:0] << 8) + 0x17) x 25 / 7 (RG006 v1.2).
int yk_board_charge_ma(uint8_t reg17, uint8_t reg18);
// ... and the discharge current, mA: ((0x18[7:4] << 8) + 0x19) x 25 / 7 (the same register's high nibble; 固件总策划 11-26).
int yk_board_discharge_ma(uint8_t reg19, uint8_t reg18);
// 0x3B (read-only bits from the chip's BSET pin or OTP): bits 3-2 the voltage it charges to, 4200/4300/4350/4400 mV;
// bit 7 the current it stops at, 300 or 200 mA.
int yk_board_full_mv(uint8_t reg3b);
int yk_board_end_ma(uint8_t reg3b);

// The 5 V charge current (docs/delivery/2026-10-31-battery-charge-limit.md): SW6106 register 0x3A, bits 5-3 pick
// 0.5/1.0/1.5/2.0/2.5/3.0/3.2/3.5 A (SW6106 I2C Register List RG006 v1.2, 2.32); the other bits are the high-voltage
// input's current and the temperature loop, left as they are. The cell (BPR 663030, 800 mAh) takes 400 mA at most, the
// chip's default read 2.5 A on the second test device (2026-10-26): 0.5 A is the lowest the chip offers.
#define YK_BOARD_CHARGE_REG 0x3A
#define YK_BOARD_CHARGE_5V_MASK 0x38
int yk_board_charge_5v_ma(uint8_t reg3a);
// The same register with only bits 5-3 changed, to 0.5 A.
uint8_t yk_board_charge_5v_lowest(uint8_t reg3a);
typedef enum {
    YK_CHARGE_SET,           // written and read back at 0.5 A
    YK_CHARGE_ALREADY,       // read at 0.5 A already: nothing written
    YK_CHARGE_NO_READ,       // 0x3A did not answer: nothing written
    YK_CHARGE_WRITE_FAILED,  // the write was not acknowledged
    YK_CHARGE_MISMATCH,      // read back as something else, or not at all
} yk_charge_result_t;
typedef struct {
    int before;  // 0x3A as read first, -1 not read
    int wrote;   // what was written, -1 nothing
    int after;   // read back after the write, -1 not read (or nothing written)
    yk_charge_result_t result;
} yk_charge_limit_t;
// The steps, with the bus passed in so the host can test them: read 0x3A; at 0.5 A already, leave it; else write it
// once with only bits 5-3 changed (no retry: a failure is logged, never in the way of starting) and read it back.
// read and write return 0 on success.
yk_charge_limit_t yk_board_charge_limit(int (*read)(void *ctx, uint8_t reg, uint8_t *value),
                                        int (*write)(void *ctx, uint8_t reg, uint8_t value), void *ctx);
// "set", "already", "no_read", "write_failed", "mismatch": the log line's result.
const char *yk_board_charge_result_name(yk_charge_result_t result);


// The shared preferences (P10): the valid range of each, a bad stored value reading as the default.
// YK_PREF_BUDDY (0.1.12, docs/delivery/2026-11-06-形象设计.md 8): who talks with you, 0 Pip, 3 Mote, 4 Dial, 5 Bloom,
// 6 the account's own buddy (Yay 0.3, BOARD_BUDDY_OWN); any other value, 1 and 2 (retired) too, reads and is set as Pip. YK_PREF_COLORWAY (Yay 0.1.19 4.7):
// the accent's colourway, 0..4 (BOARD_COLORWAY_*); any other value reads and is set as the original. YK_PREF_IDLE_RULES
// (Yay 0.3.5, docs/delivery/2026-12-08-熄屏统一和深睡间隔.md 4): the idle rules hello.ok's idleRules gave, 0 or 1; any
// other value reads and is set as 0 (the rules before). Added at the end: the others keep their numbers.
typedef enum { YK_PREF_VOLUME, YK_PREF_BRIGHTNESS, YK_PREF_SCREEN_OFF, YK_PREF_BUDDY, YK_PREF_COLORWAY, YK_PREF_IDLE_RULES } yk_pref_t;
int yk_board_pref_clamp(yk_pref_t which, int value);
int yk_board_pref_default(yk_pref_t which);
// A value read back from NVS (or -1 when missing): in range it stands, out of range it is the default.
int yk_board_pref_read(yk_pref_t which, int stored);
// The time zone (0.1.14, YK_PREF_TZ; docs/delivery/2026-11-02-system-pulldown.md 8): a POSIX TZ string newlib reads
// ("CST-8", "EST5EDT,M3.2.0,M11.1.0", "<+0530>-5:30"), at most YK_PREF_TZ_MAX - 1 characters: printable ASCII without
// spaces, starting with a letter or '<'. Anything else is not one (a bad value reads as not written).
#define YK_PREF_TZ_MAX 64
bool yk_board_tz_ok(const char *posix);
// The buddy's name (Yay 0.3, key `buddy_name`; device.ts BUDDY_SET_NAME_BYTES): what buddy.set's `name` gave it, UTF-8,
// 1 to YK_PREF_BUDDY_NAME_BYTES bytes, whole characters, no control characters. Anything else is not one (none kept:
// the buddy's own name). Whether the font draws it is the main firmware's to see first (it has the font up).
#define YK_PREF_BUDDY_NAME_BYTES 24
bool yk_board_buddy_name_ok(const char *name);
// The device's language (0.1.17, key `lang`; docs/delivery/2026-11-06-登录与开箱.md 5.4, 7): as the platform says it
// ("zh-Hans", "en", "ja", "es-419"): 2 to YK_PREF_LANG_MAX - 1 characters, a letter first, then letters, digits and '-'.
// Anything else is not one (a bad value reads as not written).
#define YK_PREF_LANG_MAX 8
bool yk_board_lang_ok(const char *tag);
// ... and its offset east of UTC now, in minutes (key `tz_off`, BOSS-2 11-02): -12:00 to +14:00.
#define YK_PREF_TZ_OFF_MIN (-720)
#define YK_PREF_TZ_OFF_MAX 840
bool yk_board_tz_offset_ok(int minutes);
