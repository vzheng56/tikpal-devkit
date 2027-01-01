// Host tests for the pure C parts of yaykit_board. Run: bash firmware/components/yaykit_board/test/run.sh
#include <stdio.h>
#include <string.h>

#include "../rtc_regs.h"
#include "../yk_board_logic.h"
#include "../yk_font_pack.h"
#include "board_speaker.h"

static int failures, checks;
#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                  \
    } while (0)

static void test_round_area(void) {
    int32_t x1 = 7, y1 = 10, x2 = 100, y2 = 465;
    yk_board_round_area(&x1, &y1, &x2, &y2);
    CHECK(x1 == 6 && y1 == 10);    // starts move down to even
    CHECK(x2 == 101 && y2 == 465); // ends move up to odd
    // An area that is already aligned stays as it is, and the full screen stays inside 466 px.
    x1 = 0, y1 = 0, x2 = 465, y2 = 465;
    yk_board_round_area(&x1, &y1, &x2, &y2);
    CHECK(x1 == 0 && y1 == 0 && x2 == 465 && y2 == 465);
    // A one-pixel area grows to the 2x2 block around it.
    x1 = x2 = 233, y1 = y2 = 120;
    yk_board_round_area(&x1, &y1, &x2, &y2);
    CHECK(x1 == 232 && x2 == 233 && y1 == 120 && y2 == 121);
}

static void test_touch_point(void) {
    int32_t x = -1, y = -1;
    // No finger: released, point untouched (LVGL keeps the last one).
    const uint8_t none[6] = {0, 0x00, 0x01, 0x10, 0x00, 0x20};
    CHECK(!yk_board_touch_point(none, 466, 466, &x, &y));
    CHECK(x == -1 && y == -1);
    // One finger at (272, 32); the high nibble of the finger byte and of the coordinate high bytes is not data.
    const uint8_t one[6] = {0, 0xF1, 0xF1, 0x10, 0x80, 0x20};
    CHECK(yk_board_touch_point(one, 466, 466, &x, &y));
    CHECK(x == 272 && y == 32);
    // Reports past the edge are clamped to the last pixel.
    const uint8_t edge[6] = {0, 0x01, 0x01, 0xD2, 0x0F, 0xFF};
    CHECK(yk_board_touch_point(edge, 466, 466, &x, &y));
    CHECK(x == 465 && y == 465);
}

static void test_audio_rates(void) {
    CHECK(yk_board_audio_rate_ok(16000));
    CHECK(yk_board_audio_rate_ok(24000));
    CHECK(!yk_board_audio_rate_ok(0));
    CHECK(!yk_board_audio_rate_ok(22050));
    CHECK(!yk_board_audio_rate_ok(48000));
}

static void test_rtc_regs(void) {
    // 2026-10-18 12:34:56 UTC, a Sunday: BCD seconds .. years, weekday 0 = Sunday.
    uint8_t r[RTC_TIME_REGS];
    rtc_regs_from_unix(1792326896, r);
    const uint8_t want[RTC_TIME_REGS] = {0x56, 0x34, 0x12, 0x18, 0, 0x10, 0x26};
    int same = 1;
    for (int i = 0; i < RTC_TIME_REGS; i++) same &= r[i] == want[i];
    CHECK(same);
    int64_t t = 0;
    CHECK(rtc_regs_to_unix(r, &t) && t == 1792326896);
    // Round trips: the first trusted second, a leap day, the last two-digit year.
    const int64_t times[] = {1767225600, 1835481599, 4102444799};
    for (int k = 0; k < 3; k++) {
        rtc_regs_from_unix(times[k], r);
        CHECK(rtc_regs_to_unix(r, &t) && t == times[k]);
    }
    rtc_regs_from_unix(1835481599, r);
    CHECK(r[3] == 0x29 && r[5] == 0x02 && r[4] == 2); // 2028-02-29, a Tuesday
    // Not trusted: oscillator stopped, before 2026, impossible or non-BCD values.
    rtc_regs_from_unix(1792326896, r);
    r[0] |= RTC_OS;
    CHECK(!rtc_regs_to_unix(r, &t));
    rtc_regs_from_unix(1767225599, r);
    CHECK(!rtc_regs_to_unix(r, &t));
    rtc_regs_from_unix(1792326896, r);
    r[5] = 0x13;
    CHECK(!rtc_regs_to_unix(r, &t));
    rtc_regs_from_unix(1792326896, r);
    r[1] = 0x1A;
    CHECK(!rtc_regs_to_unix(r, &t));
}

static void test_rtc_ctl(void) {
    // #2883 7469572738: a chip found counting 12-hour time (Control_1 0x02). Saving writes 24-hour time and clears 12_24
    // in both writes; every other bit stays as read (CAP_SEL is bit 0, CIE bit 2, EXT_TEST bit 7).
    CHECK(RTC_12_24 == 0x02 && RTC_STOP == 0x20);
    CHECK(rtc_ctl_halted(0x00) == 0x20 && rtc_ctl_running(0x00) == 0x00);
    CHECK(rtc_ctl_halted(0x02) == 0x20 && rtc_ctl_running(0x02) == 0x00);
    CHECK(rtc_ctl_halted(0x22) == 0x20 && rtc_ctl_running(0x22) == 0x00);  // halted and 12-hour, as a save cut short leaves it
    CHECK(rtc_ctl_halted(0x03) == 0x21 && rtc_ctl_running(0x03) == 0x01);  // CAP_SEL kept
    CHECK(rtc_ctl_halted(0x85) == 0xA5 && rtc_ctl_running(0x85) == 0x85);  // EXT_TEST, CIE, CAP_SEL kept
    for (int c = 0; c < 256; c++) {
        const uint8_t ctl = (uint8_t)c, h = rtc_ctl_halted(ctl), run = rtc_ctl_running(ctl);
        CHECK(!(h & RTC_12_24) && !(run & RTC_12_24) && (h & RTC_STOP) && !(run & RTC_STOP));
        CHECK((h & (uint8_t)~(RTC_STOP | RTC_12_24)) == (ctl & (uint8_t)~(RTC_STOP | RTC_12_24)));
        CHECK(run == (h & (uint8_t)~RTC_STOP));
        // Trusted only with both clear; what a save leaves running is always trusted.
        CHECK(rtc_ctl_trusted(ctl) == !(ctl & (RTC_STOP | RTC_12_24)));
        CHECK(rtc_ctl_trusted(run));
    }
    CHECK(!rtc_ctl_trusted(0x02) && !rtc_ctl_trusted(0x20) && !rtc_ctl_trusted(0x22) && rtc_ctl_trusted(0x01));
    // Why 12-hour time must not be read as ours: going on from PM 11:59:59 (0x31) the chip shows AM 12 (0x12) and then
    // 0x01..0x11, PM 12 (0x32), 0x21..0x23; read as 24-hour hours, 0x12, 0x01-0x11 and 0x21-0x23 all pass. Only the
    // control register tells them apart.
    uint8_t r[RTC_TIME_REGS];
    int64_t t = 0;
    rtc_regs_from_unix(1796428800, r);  // 2026-12-05 00:00:00 UTC
    const uint8_t pm_hours[] = {0x21, 0x22, 0x23}, am_hours[] = {0x12, 0x01, 0x11};
    for (int k = 0; k < 3; k++) {
        r[2] = pm_hours[k];
        CHECK(rtc_regs_to_unix(r, &t));
        r[2] = am_hours[k];
        CHECK(rtc_regs_to_unix(r, &t));
    }
}

static void test_battery(void) {
    // The factory firmware's own log: raw 3344 is 4012.8 mV (0x14 = 0x10, 0x15 = 0x0D; high nibble of 0x15 ignored).
    CHECK(yk_board_battery_mv(0x10, 0x0D) == 4012);
    CHECK(yk_board_battery_mv(0x10, 0xFD) == 4012);
    CHECK(yk_board_battery_mv(0x00, 0x00) == 0 && yk_board_battery_mv(0xFF, 0x0F) == 4914);
    // The factory's ends (11-26): 3.45 V is 0 %, 4.20 V and up 100 % (a charge ends about 4.3 V, not always the same:
    // 455d read 4368 full), #3194's LiHV points stretched over them in between.
    CHECK(YK_BOARD_BATT_EMPTY_MV == 3450 && YK_BOARD_BATT_FULL_MV == 4200 && YK_BOARD_BATT_TOP_MV == 4200);
    CHECK(yk_board_battery_percent(3000) == 0 && yk_board_battery_percent(YK_BOARD_BATT_EMPTY_MV) == 0 &&
          yk_board_battery_percent(3500) == 1);
    CHECK(yk_board_battery_percent(YK_BOARD_BATT_FULL_MV) == 100 && yk_board_battery_percent(4199) == 99 &&
          yk_board_battery_percent(4368) == 100 && yk_board_battery_percent(4400) == 100);
    CHECK(yk_board_battery_percent(3880) == 61 && yk_board_battery_percent(4012) == 76);
    // The bench's middle (11-27): the alerts at 3.61 V (5 %), 3.64 V (10 %), 3.675 V (15 %), 3.71 V (20 %).
    CHECK(yk_board_battery_percent(3550) == 2 && yk_board_battery_percent(3600) == 4 &&
          yk_board_battery_percent(3608) == 5 && yk_board_battery_percent(3643) == 10 &&
          yk_board_battery_percent(3650) == 11 && yk_board_battery_percent(3675) == 15 &&
          yk_board_battery_percent(3708) == 20 && yk_board_battery_percent(3790) == 45);
    // On the battery, 4.20 V and up is 100 whatever: never a full cell under 100.
    for (int mv = YK_BOARD_BATT_FULL_MV; mv <= 4600; mv += 3) CHECK(yk_board_battery_level(mv, false) == 100);
    // The deep sleep (5 %) never under 3.55 V (项目总策划 11-26): every reading under it is under 5 % (at most the floor's
    // 2 %), and the first at 5 % is 3.61 V (3608, the integer table's).
    CHECK(YK_BOARD_BATT_FLOOR_MV == 3550 && yk_board_battery_percent(YK_BOARD_BATT_FLOOR_MV) == YK_BOARD_BATT_FLOOR_PCT);
    for (int mv = 3000; mv < YK_BOARD_BATT_FLOOR_MV; mv++) CHECK(yk_board_battery_percent(mv) < YK_BOARD_BATT_FLOOR_PCT);
    int first5 = 0;
    for (int mv = 3000; mv <= 4400 && !first5; mv++)
        if (yk_board_battery_percent(mv) >= 5) first5 = mv;
    CHECK(first5 == 3608 && first5 >= YK_BOARD_BATT_FLOOR_MV);
    // Unplugged, the registers read 0: not a battery at 0 %.
    CHECK(!yk_board_battery_known(yk_board_battery_mv(0x00, 0x00)) && !yk_board_battery_known(1200));
    CHECK(yk_board_battery_known(yk_board_battery_mv(0x6C, 0x5E)) && yk_board_battery_known(3300));
    CHECK(!yk_board_battery_known(yk_board_battery_mv(0xFF, 0x0F)));  // 4.9 V: not a cell
    for (int mv = 3300, last = 0; mv <= 4400; mv += 5) {  // never goes down as the voltage goes up
        const int p = yk_board_battery_percent(mv);
        CHECK(p >= last && p >= 0 && p <= 100);
        last = p;
    }
}

/** A pack's index as gen_font_pack.py writes it. */
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void make_index(uint8_t tail[YK_FONT_PACK_TAIL], int count, const char *const langs[],
                       const uint32_t offsets[], const uint32_t sizes[]) {
    memset(tail, 0, YK_FONT_PACK_TAIL);
    memcpy(tail, "YKFP", 4);
    tail[4] = 1;
    tail[5] = (uint8_t)count;
    for (int i = 0; i < count; i++) {
        strncpy((char *)tail + 8 + 12 * i, langs[i], 4);
        put32(tail + 12 + 12 * i, offsets[i]);
        put32(tail + 16 + 12 * i, sizes[i]);
    }
    put32(tail + 56, yk_crc32(tail, 56));
}

static void test_battery_adc_and_prefs(void) {
    // V_BAT / 2 on the pin; 1.9 V at the pin is a 3.8 V cell.
    CHECK(yk_board_vbat_mv(1900) == 3800);
    CHECK(yk_board_vbus_present(2480) && !yk_board_vbus_present(40) && !yk_board_vbus_present(1599));
    // On battery the resting curve; charging takes the rise off and never says 100 % while still charging.
    CHECK(yk_board_battery_level(3880, false) == 61);
    CHECK(yk_board_battery_level(4000, true) == 61);
    CHECK(yk_board_battery_level(4300, true) == 97 && yk_board_battery_level(4460, true) == 99);
    CHECK(yk_board_battery_level(4200, false) == 100 && yk_board_battery_level(4199, false) == 99);
    CHECK(yk_board_battery_level(0, false) == -1 && yk_board_battery_level(5000, true) == -1);
    // The top guessed without the chip: 4.20 V and up, the curve's 100 (the factory 11-26; 4.30 V in 0.3 before it).
    CHECK(yk_board_battery_full(4200) && yk_board_battery_full(4420) && !yk_board_battery_full(4199) &&
          !yk_board_battery_full(4150));
    // Preferences: defaults, ranges, bad stored values read as the default.
    CHECK(yk_board_pref_default(YK_PREF_VOLUME) == 6 && yk_board_pref_default(YK_PREF_BRIGHTNESS) == 80 &&
          yk_board_pref_default(YK_PREF_SCREEN_OFF) == 30);
    CHECK(yk_board_pref_clamp(YK_PREF_VOLUME, 14) == 10 && yk_board_pref_clamp(YK_PREF_VOLUME, -2) == 0);
    CHECK(yk_board_pref_clamp(YK_PREF_BRIGHTNESS, 0) == 5 && yk_board_pref_clamp(YK_PREF_BRIGHTNESS, 101) == 100);
    CHECK(yk_board_pref_clamp(YK_PREF_SCREEN_OFF, 0) == 0 && yk_board_pref_clamp(YK_PREF_SCREEN_OFF, 3) == 15 &&
          yk_board_pref_clamp(YK_PREF_SCREEN_OFF, 99999) == 3600);
    CHECK(yk_board_pref_read(YK_PREF_VOLUME, -1) == 6 && yk_board_pref_read(YK_PREF_VOLUME, 3) == 3 &&
          yk_board_pref_read(YK_PREF_VOLUME, 200) == 6);
    CHECK(yk_board_pref_read(YK_PREF_BRIGHTNESS, 2) == 80 && yk_board_pref_read(YK_PREF_SCREEN_OFF, 0) == 0);
    // The time zone (0.1.14): the POSIX strings Yay's table gives; nothing else is one.
    CHECK(yk_board_tz_ok("CST-8") && yk_board_tz_ok("EST5EDT,M3.2.0,M11.1.0") && yk_board_tz_ok("<+0530>-5:30"));
    CHECK(!yk_board_tz_ok(NULL) && !yk_board_tz_ok("") && !yk_board_tz_ok("8CST") && !yk_board_tz_ok("CST -8") &&
          !yk_board_tz_ok("CST-8\n") && !yk_board_tz_ok("CST-8\xe2\x80\x8b"));
    char tz_long[YK_PREF_TZ_MAX + 1];
    memset(tz_long, 'A', sizeof(tz_long) - 1);
    tz_long[YK_PREF_TZ_MAX] = 0;
    CHECK(!yk_board_tz_ok(tz_long));
    tz_long[YK_PREF_TZ_MAX - 1] = 0;
    CHECK(yk_board_tz_ok(tz_long));  // 63 characters: the most
    // The device's language (0.1.17): as the platform says it, what yk_locale_ok takes (yaykit_cloud: this one has no
    // access to it).
    CHECK(yk_board_lang_ok("zh-Hans") && yk_board_lang_ok("en") && yk_board_lang_ok("ja") && yk_board_lang_ok("es-419"));
    CHECK(!yk_board_lang_ok(NULL) && !yk_board_lang_ok("") && !yk_board_lang_ok("z") && !yk_board_lang_ok("-en") &&
          !yk_board_lang_ok("9a") && !yk_board_lang_ok("en US") && !yk_board_lang_ok("zh-Hans-CN") &&
          !yk_board_lang_ok("\xe4\xb8\xad\xe6\x96\x87"));
    CHECK(yk_board_lang_ok("abcdefg") && !yk_board_lang_ok("abcdefgh"));  // 7 characters: the most
    CHECK(yk_board_tz_offset_ok(480) && yk_board_tz_offset_ok(-720) && yk_board_tz_offset_ok(840) &&
          yk_board_tz_offset_ok(345) && yk_board_tz_offset_ok(0));  // Shanghai, the ends, Kathmandu, UTC
    CHECK(!yk_board_tz_offset_ok(-721) && !yk_board_tz_offset_ok(841) && !yk_board_tz_offset_ok(-2147483647));
    // The colourway (0.1.19 4.7): after the buddy; 0..4 stand (COLORWAYS' order), missing or one this build does not
    // know is the original.
    CHECK(YK_PREF_COLORWAY == 4 && yk_board_pref_read(YK_PREF_COLORWAY, -1) == 0);
    for (int c = 0; c <= 4; c++) CHECK(yk_board_pref_read(YK_PREF_COLORWAY, c) == c && yk_board_pref_clamp(YK_PREF_COLORWAY, c) == c);
    CHECK(yk_board_pref_read(YK_PREF_COLORWAY, 5) == 0 && yk_board_pref_read(YK_PREF_COLORWAY, 254) == 0 &&
          yk_board_pref_clamp(YK_PREF_COLORWAY, 9) == 0 && yk_board_pref_clamp(YK_PREF_COLORWAY, -1) == 0);
    // The idle rules (Yay 0.3.5): after the colourway; 1 stands, missing, 0 or one this build does not know is 0.
    CHECK(YK_PREF_IDLE_RULES == 5 && yk_board_pref_default(YK_PREF_IDLE_RULES) == 0 &&
          yk_board_pref_read(YK_PREF_IDLE_RULES, -1) == 0);
    CHECK(yk_board_pref_read(YK_PREF_IDLE_RULES, 0) == 0 && yk_board_pref_read(YK_PREF_IDLE_RULES, 1) == 1 &&
          yk_board_pref_clamp(YK_PREF_IDLE_RULES, 1) == 1 && yk_board_pref_clamp(YK_PREF_IDLE_RULES, 0) == 0);
    CHECK(yk_board_pref_read(YK_PREF_IDLE_RULES, 2) == 0 && yk_board_pref_read(YK_PREF_IDLE_RULES, 254) == 0 &&
          yk_board_pref_clamp(YK_PREF_IDLE_RULES, 2) == 0 && yk_board_pref_clamp(YK_PREF_IDLE_RULES, -1) == 0);
    // The buddy (0.1.12): added after the others, which keep their numbers (NVS keys are looked up by them).
    CHECK(YK_PREF_VOLUME == 0 && YK_PREF_BRIGHTNESS == 1 && YK_PREF_SCREEN_OFF == 2 && YK_PREF_BUDDY == 3);
    // Never written (no main firmware does yet): Pip. 0 Pip, 3 Mote, 4 Dial, 5 Bloom stand.
    CHECK(yk_board_pref_default(YK_PREF_BUDDY) == 0 && yk_board_pref_read(YK_PREF_BUDDY, -1) == 0);
    CHECK(yk_board_pref_read(YK_PREF_BUDDY, 0) == 0 && yk_board_pref_read(YK_PREF_BUDDY, 3) == 3 &&
          yk_board_pref_read(YK_PREF_BUDDY, 4) == 4 && yk_board_pref_read(YK_PREF_BUDDY, 5) == 5);
    // 1 and 2 (Wow and Aha, retired) and a buddy this build does not know (a later main firmware's, or a bad byte) are
    // Pip, not a neighbour.
    CHECK(yk_board_pref_read(YK_PREF_BUDDY, 1) == 0 && yk_board_pref_read(YK_PREF_BUDDY, 2) == 0 &&
          yk_board_pref_read(YK_PREF_BUDDY, 7) == 0 && yk_board_pref_read(YK_PREF_BUDDY, 254) == 0 &&
          yk_board_pref_read(YK_PREF_BUDDY, 255) == 0);
    CHECK(yk_board_pref_clamp(YK_PREF_BUDDY, 3) == 3 && yk_board_pref_clamp(YK_PREF_BUDDY, 5) == 5 &&
          yk_board_pref_clamp(YK_PREF_BUDDY, 1) == 0 && yk_board_pref_clamp(YK_PREF_BUDDY, 7) == 0 &&
          yk_board_pref_clamp(YK_PREF_BUDDY, -1) == 0);
    // Yay 0.3: 6 is the account's own buddy (BOARD_BUDDY_OWN), read and kept as it is.
    CHECK(yk_board_pref_read(YK_PREF_BUDDY, 6) == 6 && yk_board_pref_clamp(YK_PREF_BUDDY, 6) == 6);
    // Its name (buddy.set's `name`): UTF-8, whole characters, 1..24 bytes, no control characters.
    CHECK(yk_board_buddy_name_ok("Pip") && yk_board_buddy_name_ok("团团") && yk_board_buddy_name_ok("ポチ") &&
          yk_board_buddy_name_ok("Bloom2") && yk_board_buddy_name_ok("一二三四五六七八"));  // 8 Han: 24 bytes
    CHECK(!yk_board_buddy_name_ok("一二三四五六七八九") && !yk_board_buddy_name_ok("abcdefghijklmnopqrstuvwxy"));  // 25+
    CHECK(yk_board_buddy_name_ok("abcdefghijklmnopqrstuvwx"));  // 24 ASCII
    CHECK(!yk_board_buddy_name_ok("") && !yk_board_buddy_name_ok(NULL) && !yk_board_buddy_name_ok("a\nb") &&
          !yk_board_buddy_name_ok("a\x7f"));
    CHECK(!yk_board_buddy_name_ok("\xe5\x9b") && !yk_board_buddy_name_ok("\xc0\xaf") && !yk_board_buddy_name_ok("\xed\xa0\x80") &&
          !yk_board_buddy_name_ok("\xf4\x90\x80\x80") && !yk_board_buddy_name_ok("\x80" "a"));  // cut, overlong, surrogate, past Unicode, stray
    CHECK(yk_board_buddy_name_ok("\xf0\x9f\x98\x80") );  // a whole 4-byte character is UTF-8 (the platform keeps emoji out)
}

static void test_font_pack(void) {
    CHECK(yk_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);  // the standard check value
    const uint32_t part = 0x300000;
    uint8_t tail[YK_FONT_PACK_TAIL];
    const char *const langs[] = {"zh", "ja"};
    const uint32_t offs[] = {0, 1300000}, sizes[] = {1290000, 1100000};
    make_index(tail, 2, langs, offs, sizes);
    yk_font_pack_t p;
    CHECK(yk_font_pack_parse(tail, part, &p) && p.count == 2);
    CHECK(!strcmp(p.fonts[0].lang, "zh") && p.fonts[0].offset == 0 && p.fonts[0].size == 1290000);
    CHECK(!strcmp(p.fonts[1].lang, "ja") && p.fonts[1].offset == 1300000 && p.fonts[1].size == 1100000);
    // Which font first: the language's own, the others after it as fallbacks.
    int order[YK_FONT_PACK_MAX];
    CHECK(yk_font_pack_order(&p, "ja", order) == 2 && order[0] == 1 && order[1] == 0);
    CHECK(yk_font_pack_order(&p, "ja-JP", order) == 2 && order[0] == 1);
    CHECK(yk_font_pack_order(&p, "JA", order) == 2 && order[0] == 1);
    CHECK(yk_font_pack_order(&p, "zh-CN", order) == 2 && order[0] == 0 && order[1] == 1);
    CHECK(yk_font_pack_order(&p, "en", order) == 2 && order[0] == 0 && order[1] == 1);  // Latin is in both
    CHECK(yk_font_pack_order(&p, "es-419", order) == 2 && order[0] == 0);
    CHECK(yk_font_pack_order(&p, NULL, order) == 2 && order[0] == 0);
    CHECK(yk_font_pack_order(&p, "jav", order) == 2 && order[0] == 0);  // not "ja"
    // What an old partition (one font, the rest erased) or a damaged index reads as: no pack.
    uint8_t erased[YK_FONT_PACK_TAIL];
    memset(erased, 0xFF, sizeof(erased));
    CHECK(!yk_font_pack_parse(erased, part, &p) && p.count == 0);
    uint8_t bad[YK_FONT_PACK_TAIL];
    memcpy(bad, tail, sizeof(bad));
    bad[20] ^= 1;  // a changed offset: the CRC no longer matches
    CHECK(!yk_font_pack_parse(bad, part, &p));
    const uint32_t over[] = {0, part - YK_FONT_PACK_TAIL - 100};  // the second font would run into the index
    make_index(tail, 2, langs, over, sizes);
    CHECK(!yk_font_pack_parse(tail, part, &p));
    const uint32_t far[] = {0, 0xFFFFFFF0u};  // an offset past the end: no wrap-around
    make_index(tail, 2, langs, far, sizes);
    CHECK(!yk_font_pack_parse(tail, part, &p));
    make_index(tail, 2, langs, offs, sizes);
    tail[5] = 5;  // more fonts than an index holds
    CHECK(!yk_font_pack_parse(tail, part, &p));
    const char *const unnamed[] = {"", "ja"};
    make_index(tail, 2, unnamed, offs, sizes);
    CHECK(!yk_font_pack_parse(tail, part, &p));
    // One font is a pack too.
    make_index(tail, 1, langs, offs, sizes);
    CHECK(yk_font_pack_parse(tail, part, &p) && p.count == 1);
    CHECK(yk_font_pack_order(&p, "ja", order) == 1 && order[0] == 0);
}

// The charge current the cases below H7 were written with: 250 mA x 0.48 Ω = 120 mV, the fixed rise before 0.3.5, so
// they keep their numbers (they are about the states and the smoothing, not the rise).
#define OLD_RISE_MA 250

// `n` readings `gap_ms` apart, the first `gap_ms` after `t`, the same voltage, USB, 0x11 and charge current each time;
// returns the time of the last.
static int64_t feed_ma(yk_board_batt_t *b, int64_t t, int gap_ms, int n, int mv, bool usb, int sys, int ma) {
    for (int i = 0; i < n; i++) yk_board_batt_feed(b, t += gap_ms, mv, usb, sys, ma);
    return t;
}
static int64_t feed_n(yk_board_batt_t *b, int64_t t, int gap_ms, int n, int mv, bool usb, int sys) {
    return feed_ma(b, t, gap_ms, n, mv, usb, sys, OLD_RISE_MA);
}

static void test_battery_display(void) {
    // H1: the registers, from the two snapshots (docs/delivery/2026-10-31-battery-display.md 3). Old Tikpal, on USB:
    // 0x11 = 0x12 (port B, charging), 0x14/0x15 = DE 5C (3952 mV), 0x17/0x18 = A0 00 (571 mA).
    CHECK((0x12 & YK_SW6106_SYS_CHARGING) && !(0x00 & YK_SW6106_SYS_CHARGING));
    CHECK(yk_board_battery_mv(0xDE, 0x5C) == 3952);
    CHECK(yk_board_charge_ma(0xA0, 0x00) == 571 && yk_board_charge_ma(0x00, 0x00) == 0);
    CHECK(yk_board_charge_ma(0x00, 0xF1) == 914);  // the top nibble is the discharge current's
    // The discharge current: 0x19 and 0x18's top nibble, the same scale (25/7 mA a step); the low nibble is the charge's.
    CHECK(yk_board_discharge_ma(0xA0, 0x00) == 571 && yk_board_discharge_ma(0x00, 0x0F) == 0);
    CHECK(yk_board_discharge_ma(0x00, 0x1F) == 914 && yk_board_discharge_ma(0xFF, 0xF0) == 14625);
    CHECK(yk_board_full_mv(0x7C) == 4400 && yk_board_end_ma(0x7C) == 300);  // the second test device
    CHECK(yk_board_full_mv(0xFC) == 4400 && yk_board_end_ma(0xFC) == 200);  // old Tikpal
    CHECK(yk_board_full_mv(0x00) == 4200 && yk_board_full_mv(0x04) == 4300 && yk_board_full_mv(0x08) == 4350);
    CHECK(strcmp(yk_board_batt_state_name(YK_BOARD_BATT_DISCHARGING), "discharging") == 0 &&
          strcmp(yk_board_batt_state_name(YK_BOARD_BATT_CHARGING), "charging") == 0 &&
          strcmp(yk_board_batt_state_name(YK_BOARD_BATT_FULL), "full") == 0 &&
          strcmp(yk_board_batt_state_name(YK_BOARD_BATT_STOPPED), "stopped") == 0 &&
          strcmp(yk_board_batt_state_name(YK_BOARD_BATT_UNKNOWN), "unknown") == 0);
    CHECK(yk_board_batt_fault_name(YK_BOARD_BATT_FAULT_NONE) == NULL &&
          strcmp(yk_board_batt_fault_name(YK_BOARD_BATT_FAULT_NO_RISE), "no_rise") == 0);

    // H2: states. Plugged in, the chip charging.
    yk_board_batt_t b = {0};
    int64_t t = feed_n(&b, 0, 30000, 1, 3800, true, 0x12);
    CHECK(b.state == YK_BOARD_BATT_CHARGING && b.charging && !b.low && b.fault == YK_BOARD_BATT_FAULT_NONE);
    // The charger off right after plugging in: still charging for the first minute, then stopped after a minute off.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 10000, 6, 3800, true, 0x02);  // 0..50 s
    CHECK(b.state == YK_BOARD_BATT_CHARGING && b.charging);
    t = feed_n(&b, t, 10000, 1, 3800, true, 0x02);  // 60 s: a minute plugged in, the charger off a minute
    CHECK(b.state == YK_BOARD_BATT_STOPPED && !b.charging);
    // Charging, then the charger off below the top: stopped only once it has been off a minute.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 4, 3900, true, 0x12);  // 0..90 s charging
    t = feed_n(&b, t, 30000, 2, 3900, true, 0x02);  // off at 120 s, 150 s
    CHECK(b.state == YK_BOARD_BATT_CHARGING);
    t = feed_n(&b, t, 30000, 1, 3900, true, 0x02);  // 180 s: off a minute
    CHECK(b.state == YK_BOARD_BATT_STOPPED);
    t = feed_n(&b, t, 30000, 1, 3900, true, 0x12);  // charging again
    CHECK(b.state == YK_BOARD_BATT_CHARGING);
    // Full: the charger off at the top after the first minute; kept while the chip tops up, until unplugged.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 3, 4380, true, 0x12);  // 4380 - 120 = 4260: the curve's 100, 99 while charging
    CHECK(b.state == YK_BOARD_BATT_CHARGING && b.percent == 99);
    t = feed_n(&b, t, 30000, 1, 4400, true, 0x02);
    CHECK(b.state == YK_BOARD_BATT_FULL && !b.charging);
    t = feed_n(&b, t, 30000, 4, 4310, true, 0x12);  // topping up from the recharge point (4.3 V at the 4.4 V setting)
    CHECK(b.state == YK_BOARD_BATT_FULL);
    t = feed_n(&b, t, 30000, 1, 4350, false, -1);
    CHECK(b.state == YK_BOARD_BATT_DISCHARGING);
    t = feed_n(&b, t, 30000, 1, 4350, true, 0x02);  // plugged in again at the top: the first minute is charging
    CHECK(b.state == YK_BOARD_BATT_CHARGING);
    // Full at 4.20 V (the factory 11-26): the charger off under it is stopped, at or over it full.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 3, 4150, true, 0x12);
    t = feed_n(&b, t, 30000, 4, 4150, true, 0x02);  // off at 4.15 V, past the minute's grace
    CHECK(b.state == YK_BOARD_BATT_STOPPED && !b.full && b.percent < 100);
    t = feed_n(&b, t, 30000, 4, 4199, true, 0x02);  // and just under YK_BOARD_BATT_FULL_MV: still stopped
    CHECK(b.state == YK_BOARD_BATT_STOPPED && !b.full);
    t = feed_n(&b, t, 30000, 1, 4200, true, 0x02);  // at it: full
    CHECK(b.state == YK_BOARD_BATT_FULL);
    // 455d's full charge (4368): full, and up to 100 one a reading; unplugged at it, 100 on the battery.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 4, 4300, true, 0x12);
    t = feed_n(&b, t, 30000, 1, 4368, true, 0x02);
    CHECK(b.state == YK_BOARD_BATT_FULL);
    t = feed_n(&b, t, 30000, 10, 4368, true, 0x02);
    CHECK(b.percent == 100);
    t = feed_n(&b, t, 30000, 1, 4330, false, -1);
    CHECK(b.state == YK_BOARD_BATT_DISCHARGING && b.percent == 100);
    // The chip did not answer: unknown, charging guessed from the voltage, never full.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 1, 3900, true, -1);
    CHECK(b.state == YK_BOARD_BATT_UNKNOWN && b.charging);
    t = feed_n(&b, t, 30000, 200, 4300, true, -1);  // the top guessed (4.20 V and up): not charging; 99, never 100
    CHECK(b.state == YK_BOARD_BATT_UNKNOWN && !b.charging && b.percent == 99);
    // On the battery the chip does not matter.
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 3880, false, -1);
    CHECK(b.state == YK_BOARD_BATT_DISCHARGING && !b.charging && b.percent == 61);

    // H3: smoothing. 18 % on the battery, plugged in: no jump, then 1 at most a reading.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 4, 3720, false, 0x00);
    const int before = b.percent;
    CHECK(before == 21);
    t = feed_n(&b, t, 30000, 1, 4020, true, 0x12);  // reads 77 % under charge (4020 - 120 = 3900: 62 %)
    CHECK(b.percent == before + 1);
    for (int i = 0; i < 10; i++) {
        const int was = b.percent;
        t = feed_n(&b, t, 30000, 1, 4020, true, 0x12);
        CHECK(b.percent - was <= 1 && b.percent >= was);
    }
    CHECK(b.percent == before + 11);
    // Read often: no faster (readings under 10 s apart do not move it).
    int was = b.percent;
    t = feed_n(&b, t, 2000, 4, 4020, true, 0x12);
    CHECK(b.percent == was);
    t = feed_n(&b, t, 2000, 1, 4020, true, 0x12);  // 10 s after the last move
    CHECK(b.percent == was + 1);
    // Lower readings while plugged in do not take it down.
    was = b.percent;
    t = feed_n(&b, t, 30000, 4, 3700, true, 0x12);  // the average falls to 3700 (3700 - 120: 3 %)
    CHECK(b.percent >= was);
    was = b.percent;
    t = feed_n(&b, t, 30000, 4, 3700, true, 0x12);
    CHECK(b.percent == was);
    // Unplugged: no jump; down 1 at most a reading towards the resting value; never up on the battery.
    t = feed_n(&b, t, 30000, 1, 3760, false, -1);  // 3760: 33 %
    CHECK(b.percent == was - 1);
    for (int i = 0; i < 40; i++) t = feed_n(&b, t, 30000, 1, 3760, false, -1);
    CHECK(b.percent == 33);
    t = feed_n(&b, t, 30000, 4, 3900, false, -1);  // a higher reading on the battery: stays
    CHECK(b.percent == 33);
    // The average starts again on plugging: the reading just after unplugging is not mixed with the charging ones.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 4, 4300, true, 0x12);
    t = feed_n(&b, t, 30000, 1, 3800, false, -1);
    CHECK(b.avg_mv == 3800 && b.count == 1);
    t = feed_n(&b, t, 30000, 1, 3780, false, -1);
    CHECK(b.avg_mv == 3790);
    // The first reading after start is taken as it is (no number before it).
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 4020, true, 0x12);  // 4020 - 120 = 3900
    CHECK(b.percent == 62);

    // H4: 100 only once full; then 1 a reading up to 100; a top-up does not take it back; unknown never 100.
    // Full while charging at the top (项目总策划 11-26): the constant-voltage stage, raw 4400 (4280 with the rise off),
    // read every 2 s as Yay does. Plugged at 2 s: the grace ends at 62 s, the minute's count runs from there.
    CHECK(YK_BOARD_BATT_TOP_HOLD_MS == 60000);
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 2000, 30, 4400, true, 0x12);  // 2..60 s: in the grace
    CHECK(b.state == YK_BOARD_BATT_CHARGING && !b.top_held && b.percent == 99);
    t = feed_n(&b, t, 2000, 1, 4400, true, 0x12);  // 62 s: the count starts
    CHECK(b.top_held && b.top_ms == 62000);
    t = feed_n(&b, t, 2000, 29, 4400, true, 0x12);  // 120 s: 58 s at the top
    t = feed_n(&b, t, 1000, 1, 4400, true, 0x12);  // 121 s: 59 s, still 99
    CHECK(!b.full && b.state == YK_BOARD_BATT_CHARGING && b.percent == 99);
    t = feed_n(&b, t, 1000, 1, 4400, true, 0x12);  // 122 s: a minute: full, the chip still charging
    CHECK(b.full && b.state == YK_BOARD_BATT_FULL && !b.charging);
    t = feed_n(&b, t, 2000, 5, 4400, true, 0x12);  // 10 s on: 100
    CHECK(b.percent == 100);
    t = feed_n(&b, t, 2000, 30, 4380, true, 0x02);  // the chip stopping after it changes nothing
    CHECK(b.state == YK_BOARD_BATT_FULL && b.percent == 100);
    t = feed_n(&b, t, 2000, 1, 4330, false, -1);  // unplugged: gone
    CHECK(!b.full && b.state == YK_BOARD_BATT_DISCHARGING && !b.top_held);
    // One reading over it alone (the average still under): no count; 4250 raw (4130) never full while charging.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 2000, 60, 4250, true, 0x12);
    t = feed_n(&b, t, 2000, 1, 4400, true, 0x12);
    CHECK(!b.top_held);
    t = feed_n(&b, t, 2000, 90, 4250, true, 0x12);
    CHECK(!b.full && b.state == YK_BOARD_BATT_CHARGING && b.percent < 100);
    // A reading under the line in the middle: the minute starts again from the next one over it.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 2000, 31, 4400, true, 0x12);  // to 62 s: the count from 62 s
    t = feed_n(&b, t, 2000, 20, 4400, true, 0x12);  // 102 s: 40 s at the top
    t = feed_n(&b, t, 2000, 1, 4200, true, 0x12);   // 104 s: 4080 with the rise off: under
    CHECK(!b.top_held);
    t = feed_n(&b, t, 2000, 1, 4400, true, 0x12);   // 106 s: again from here
    CHECK(b.top_held && b.top_ms == 106000);
    t = feed_n(&b, t, 2000, 29, 4400, true, 0x12);  // 164 s: 58 s
    CHECK(!b.full);
    t = feed_n(&b, t, 2000, 1, 4400, true, 0x12);   // 166 s: a minute
    CHECK(b.full);
    // The chip not answering (unknown) at the top for long: never full, 99 at most.
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 2000, 300, 4400, true, -1);
    CHECK(!b.full && b.state == YK_BOARD_BATT_UNKNOWN && b.percent == 99);
    // A missed read of the chip breaks the count (it wants the chip answering throughout).
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 2000, 40, 4400, true, 0x12);
    t = feed_n(&b, t, 2000, 1, 4400, true, -1);
    CHECK(!b.top_held);
    // The chip's own full (the charger off at the top) as before: 20 readings under the line, then off at 4400.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 20, 4318, true, 0x12);  // 4318 - 120 = 4198: 99 while charging, never at the top
    CHECK(b.percent == 99 && !b.full);
    t = feed_n(&b, t, 30000, 1, 4400, true, 0x02);
    CHECK(b.state == YK_BOARD_BATT_FULL && b.percent == 100);
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 3, 4000, true, 0x12);  // 61 % (4000 - 120)
    CHECK(b.percent == 61);
    t = feed_n(&b, t, 30000, 1, 4260, true, 0x02);  // the chip stops early (300 mA end current): full at once,
    CHECK(b.state == YK_BOARD_BATT_FULL && b.percent == 62);  // not stopped for a reading while the average catches up
    for (int i = 0; i < 60; i++) t = feed_n(&b, t, 30000, 1, i % 5 ? 4260 : 4290, true, i % 7 ? 0x02 : 0x12);
    CHECK(b.state == YK_BOARD_BATT_FULL && b.percent == 100);  // 1 a reading up to 100 once full
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 300, 4450, true, -1);
    CHECK(b.percent == 99);
    // Already 100 on the battery and plugged in: it does not go down to 99 for it.
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 1, 4340, false, -1);
    CHECK(b.percent == 100);
    feed_n(&b, t, 30000, 3, 4380, true, 0x12);
    CHECK(b.percent == 100);

    // H5: low and the fault, apart (固件总策划 11-26). Low: charging and the number's reckoning (avg - rise) on the
    // table's 0 %, so charging never shows 0 %: the integer table's 1 % starts at 3500 (3450-3499 compute 0 %).
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 3500 + YK_BOARD_CHARGE_RISE_MV - 1, true, 0x12);  // 3499: 0 %, the words
    CHECK(b.low && b.charging && yk_board_battery_percent(3499) == 0);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 3500 + YK_BOARD_CHARGE_RISE_MV, true, 0x12);  // 3500: 1 %, the number
    CHECK(!b.low && b.percent == 1 && yk_board_battery_percent(3500) == 1);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 3450 + YK_BOARD_CHARGE_RISE_MV, true, 0x12);  // the table's 0 % itself: the words
    CHECK(b.low);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 3400, false, -1);  // on the battery: never low, whatever the number
    CHECK(!b.low && b.percent == 0);
    // The fault: the raw average still under 3.30 V after 30 minutes plugged in (the cell, not the table).
    CHECK(YK_BOARD_BATT_FAULT_MV == 3300 && YK_BOARD_BATT_NO_RISE_MS == 1800000);
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 1, 3150, true, 0x12);
    CHECK(b.low && b.state == YK_BOARD_BATT_CHARGING && b.fault == YK_BOARD_BATT_FAULT_NONE);
    t = feed_n(&b, t, 30000, 59, 3200, true, 0x12);  // 30 min - 30 s
    CHECK(b.low && b.fault == YK_BOARD_BATT_FAULT_NONE);
    t = feed_n(&b, t, 30000, 1, 3200, true, 0x12);  // 30 min plugged in, still under 3.3 V
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NO_RISE);
    t = feed_n(&b, t, 30000, 4, 3700, true, 0x12);  // rising after all: told once, kept until unplugged
    CHECK(!b.low && b.fault == YK_BOARD_BATT_FAULT_NO_RISE);
    t = feed_n(&b, t, 30000, 1, 3150, false, -1);  // unplugged: cleared
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NONE && !b.low);
    t = feed_n(&b, t, 30000, 1, 3150, true, 0x02);  // plugged in again: the 30 min start again (the chip stopped)
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NONE);
    t = feed_n(&b, t, 30000, 60, 3150, true, 0x02);
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NO_RISE && b.state == YK_BOARD_BATT_STOPPED && !b.low);
    // Its line, either side: 3299 told, 3301 not; 3400 charging 30 minutes not told, but low on the screen.
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 61, 3299, true, 0x12);
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NO_RISE);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 61, 3301, true, 0x12);
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NONE && b.low);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 61, 3400, true, 0x12);
    CHECK(b.fault == YK_BOARD_BATT_FAULT_NONE && b.low);
    // The chip not answering: low and the fault all the same.
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 61, 3100, true, -1);
    CHECK(b.low && b.fault == YK_BOARD_BATT_FAULT_NO_RISE && b.state == YK_BOARD_BATT_UNKNOWN);

    // H6: the guards' level is this reading straight from the voltage. On the battery it is the old percent for
    // every voltage, so a guard at 5 % (3.61 V on the 11-27 table) fires on that reading, smoothing or not.
    for (int mv = 3000; mv <= 4400; mv += 7) {
        b = (yk_board_batt_t){0};
        feed_n(&b, 0, 30000, 1, 4000, false, -1);  // the screen at 80 %: the smoothed number lags
        feed_n(&b, 30000, 30000, 1, mv, false, -1);
        CHECK(b.level == yk_board_battery_level(mv, false));
    }
    b = (yk_board_batt_t){0};
    t = feed_n(&b, 0, 30000, 1, 4000, false, -1);  // 80 % on the screen, then the voltage falls fast
    int fired_level = -1, fired_shown = -1, empty_reads = 0;
    for (int i = 0; i < 40 && fired_level < 0; i++) {
        t = feed_n(&b, t, 10000, 1, 3650 - i * 5, false, -1);
        empty_reads = b.level <= 5 ? empty_reads + 1 : 0;  // yay_power: 5 % twice in a row
        if (empty_reads == 2) fired_level = i, fired_shown = b.percent;
    }
    CHECK(fired_level == 9);  // 3610 mV then 3605 mV: 5 % twice, over the 3.55 V floor (3.565 V in 0.3)
    CHECK(fired_shown > 5);    // the screen's smoothed number had not got there yet: the guard does not wait for it
    // Plugged in, the level takes the rise off as the old percent did, but is not capped at 99.
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 4000, true, 0x12);
    CHECK(b.level == yk_board_battery_level(4000, true) && b.level == 61);
    b = (yk_board_batt_t){0};
    feed_n(&b, 0, 30000, 1, 4460, true, 0x12);
    CHECK(b.level == 100);

    // H7: the charging rise by the charge current (0.3.5, BOSS-2 12-08; #2883 7507618815).
    CHECK(yk_board_charge_rise_mv(OLD_RISE_MA, 0) == YK_BOARD_CHARGE_RISE_MV);
    CHECK(yk_board_charge_rise_mv(435, 0) == 209 && yk_board_charge_rise_mv(392, 0) == 188);  // 12-08's two devices
    CHECK(yk_board_charge_rise_mv(0, 0) == 0 && yk_board_charge_rise_mv(0, 3600000) == 0);  // no current, no rise
    CHECK(yk_board_charge_rise_mv(687, 0) == 330 && yk_board_charge_rise_mv(688, 0) == 330);  // at most 330
    CHECK(yk_board_charge_rise_mv(3000, 0) == YK_BOARD_CHARGE_RISE_MAX_MV);
    // Not read: 0 for the first minute after the plugging or the start, the fixed 120 after it.
    CHECK(yk_board_charge_rise_mv(-1, 0) == 0 && yk_board_charge_rise_mv(-1, YK_BOARD_RISE_WAIT_MS - 1) == 0);
    CHECK(yk_board_charge_rise_mv(-1, YK_BOARD_RISE_WAIT_MS) == YK_BOARD_CHARGE_RISE_MV);

    // 三号机 12-08 08:05:56, woken by the plugging: 4096 at rest (87 %); the start reads 4098 with no current yet, 2 s
    // later 3982 under the start's load, the chip not charging; from 30 s 4300 at 435 mA, then 1 mV to 6 mV a minute
    // more as the cell charges. Before 0.3.5 the start showed curve(4098 - 120) = 75 % (71 at its first line).
    CHECK(yk_board_battery_percent(4096) == 87 && yk_board_battery_percent(4098 - YK_BOARD_CHARGE_RISE_MV) == 71);
    const int at_rest = yk_board_battery_percent(4098);  // 88: the start's reading as it is
    b = (yk_board_batt_t){0};
    t = feed_ma(&b, 0, 1, 1, 4098, true, 0x00, -1);   // the start: the chip's current not read yet
    CHECK(b.percent == at_rest && b.rise_mv == 0 && b.charging);
    t = feed_ma(&b, t, 2000, 1, 3982, true, 0x00, 0);  // the start's load, the chip answering 0 mA: no rise
    CHECK(b.percent == at_rest && b.rise_mv == 0);
    t = feed_ma(&b, t, 10000, 3, 4000, true, 0x00, -1);  // to 32 s, the current not read: 0 within the minute
    CHECK(b.percent == at_rest && b.rise_mv == 0);
    for (int i = 0; i < 30; i++) {  // 30 s apart to 15 min: 435 mA, the voltage up 3 mV a reading
        const int was = b.percent;
        t = feed_ma(&b, t, 30000, 1, 4300 + 3 * i, true, 0x12, 435);
        CHECK(b.rise_mv == 209 && b.percent >= was && b.percent <= was + 1 && b.percent >= at_rest);
    }
    // The last four, 4378..4387, each 209 off: 4173 at rest, 96 %, the number caught up with it 1 a reading.
    CHECK(b.rest_mv == 4173 && b.percent == yk_board_battery_percent(b.rest_mv) && b.percent == 96);
    // The fixed 120 would have shown it near full there (the middle of a charge high, 12-08).
    CHECK(yk_board_battery_percent(4387 - YK_BOARD_CHARGE_RISE_MV) == 100);

    // The current not read at all (the chip not answering it): 0 the first minute, then the fixed 120 as before.
    b = (yk_board_batt_t){0};
    t = feed_ma(&b, 0, 10000, 6, 4100, true, 0x12, -1);  // 10..60 s from the first reading at 10 s
    CHECK(b.rise_mv == 0 && b.percent == yk_board_battery_percent(4100));
    t = feed_ma(&b, t, 10000, 1, 4100, true, 0x12, -1);  // 70 s: 60 s since the start
    CHECK(b.rise_mv == YK_BOARD_CHARGE_RISE_MV);
    // ... and from a plugging as from a start: unplugged, then plugged in again, the minute is from the plugging.
    t = feed_ma(&b, t, 10000, 1, 4000, false, -1, -1);
    CHECK(b.rise_mv == 0 && b.state == YK_BOARD_BATT_DISCHARGING);
    t = feed_ma(&b, t, 10000, 1, 4000, true, 0x12, -1);
    CHECK(b.rise_mv == 0);
    t = feed_ma(&b, t, 59999, 1, 4000, true, 0x12, -1);
    CHECK(b.rise_mv == 0);
    t = feed_ma(&b, t, 1, 1, 4000, true, 0x12, -1);
    CHECK(b.rise_mv == YK_BOARD_CHARGE_RISE_MV);
    // The rise is each reading's own: the average of readings with their own taken off, not the last one's.
    b = (yk_board_batt_t){0};
    t = feed_ma(&b, 0, 10000, 1, 4100, true, 0x12, 0);
    t = feed_ma(&b, t, 10000, 1, 4300, true, 0x12, 400);  // 4300 - 192 = 4108
    CHECK(b.avg_mv == 4200 && b.rest_mv == 4104 && b.rise_mv == 192);
    // The end of the charge: the current down to the end current, the rise with it, the number up to the top. Full by
    // the top's minute once the reading with its rise off is at 4.20 V (4300 at 200 mA: 4204).
    b = (yk_board_batt_t){0};
    t = feed_ma(&b, 0, 2000, 31, 4300, true, 0x12, 200);  // to 62 s: past the grace, the count starts
    CHECK(b.top_held && !b.full && b.rise_mv == 96);
    t = feed_ma(&b, t, 2000, 30, 4300, true, 0x12, 200);  // a minute at the top
    CHECK(b.full && b.state == YK_BOARD_BATT_FULL);
    // ... but at 400 mA the same 4300 is 4108 at rest: charging, no count.
    b = (yk_board_batt_t){0};
    feed_ma(&b, 0, 2000, 100, 4300, true, 0x12, 400);
    CHECK(!b.top_held && !b.full && b.state == YK_BOARD_BATT_CHARGING);
    // Low by the current's rise too: 3600 at 300 mA is 3456 at rest (the table's 0 %): the words; at 100 mA, 3552: 2 %.
    b = (yk_board_batt_t){0};
    feed_ma(&b, 0, 30000, 1, 3600, true, 0x12, 300);
    CHECK(b.low);
    b = (yk_board_batt_t){0};
    feed_ma(&b, 0, 30000, 1, 3600, true, 0x12, 100);
    CHECK(!b.low && b.percent == 2);
    // On the battery the current is not looked at.
    b = (yk_board_batt_t){0};
    feed_ma(&b, 0, 30000, 1, 3880, false, -1, 435);
    CHECK(b.rise_mv == 0 && b.percent == 61 && b.rest_mv == 3880);
}

/** Readings into the calibration, `gap_ms` apart: the last result (and *k). */
static yk_board_cal_result_t cal_n(yk_board_cal_t *c, int64_t *t, int gap_ms, int n, bool usb, int chip, int ma, int adc,
                                   int *k) {
    yk_board_cal_result_t r = YK_BOARD_CAL_NONE;
    for (int i = 0; i < n; i++) {
        const yk_board_cal_result_t got = yk_board_cal_feed(c, *t += gap_ms, usb, chip, ma, adc, k);
        if (got != YK_BOARD_CAL_NONE) r = got;
    }
    return r;
}

static void test_battery_cal(void) {
    // 455d (the new board, 11-24): the ADC 4200 against the chip's 4368 when full (7 mA), 4244 against 4408 at the end of
    // the charge (71–92 mA): k about 1.039, and the ADC then within 20 mV of the chip. Its logs' readings, and two made
    // up a few mV either side of the full one.
    yk_board_cal_t c = {0};
    int64_t t = 0;
    int k = 0;
    static const struct {
        int adc, chip, ma;
    } NEW[] = {{4244, 4408, 92}, {4240, 4407, 78}, {4238, 4408, 75}, {4244, 4408, 71},
               {4200, 4368, 7},  {4200, 4368, 7},  {4202, 4370, 3},  {4198, 4366, 0}};
    yk_board_cal_result_t r = YK_BOARD_CAL_NONE;
    for (int i = 0; i < 8; i++) {
        r = yk_board_cal_feed(&c, t += 30000, true, NEW[i].chip, NEW[i].ma, NEW[i].adc, &k);
        CHECK(r == (i < 7 ? YK_BOARD_CAL_NONE : YK_BOARD_CAL_READY));
    }
    CHECK(k >= 10380 && k <= 10400);
    for (int i = 0; i < 8; i++) {
        const int d = yk_board_cal_apply(NEW[i].adc, k) - NEW[i].chip;
        CHECK(d >= -20 && d <= 20);
    }
    CHECK(yk_board_cal_should_write(YK_BOARD_CAL_ONE, k));  // never calibrated: stored
    CHECK(yk_board_cal_should_write(0, k));                 // nothing kept (or not believable): as from 1
    // Done for this plugging: more readings give nothing; unplugged and plugged again, it is taken again.
    CHECK(cal_n(&c, &t, 30000, 20, true, 4368, 7, 4200, &k) == YK_BOARD_CAL_NONE);
    cal_n(&c, &t, 30000, 1, false, -1, -1, 4100, &k);
    CHECK(!c.done && c.n == 0);
    CHECK(cal_n(&c, &t, 30000, 8, true, 4368, 7, 4200, &k) == YK_BOARD_CAL_READY && k == 10400);
    CHECK(!yk_board_cal_should_write(10386, k));  // 0.13 % off the one kept: not written again
    // 72aa (an old board): 3808 against 3811 (near enough the same): k about 1.001, not worth a write over 1.
    c = (yk_board_cal_t){0};
    CHECK(cal_n(&c, &t, 30000, 8, true, 3811, 80, 3808, &k) == YK_BOARD_CAL_READY && k == 10008);
    CHECK(!yk_board_cal_should_write(YK_BOARD_CAL_ONE, k));
    // The charge current over 100 mA (72aa's 564 mA in the constant-current stage): not taken, however long.
    c = (yk_board_cal_t){0};
    CHECK(cal_n(&c, &t, 30000, 40, true, 3811, 564, 3808, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    // Not read (-1), out of 3.3–4.5 V, on the battery: not taken.
    CHECK(cal_n(&c, &t, 30000, 10, true, -1, 7, 4200, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    CHECK(cal_n(&c, &t, 30000, 10, true, 4368, -1, 4200, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    CHECK(cal_n(&c, &t, 30000, 10, true, 4600, 7, 4400, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    CHECK(cal_n(&c, &t, 30000, 10, true, 3250, 7, 3260, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    CHECK(cal_n(&c, &t, 30000, 10, false, 4368, 7, 4200, &k) == YK_BOARD_CAL_NONE && c.n == 0);
    // Readings 2 s apart: kept 17 s apart at least, so 8 of them span over 2 minutes before a k.
    c = (yk_board_cal_t){0};
    const int64_t from = t;
    int64_t ready_at = -1;
    for (int i = 0; i < 200 && ready_at < 0; i++)
        if (yk_board_cal_feed(&c, t += 2000, true, 4368, 7, 4200, &k) == YK_BOARD_CAL_READY) ready_at = t;
    CHECK(ready_at - from >= 120000 && ready_at - from <= 140000);
    // Out of 0.92–1.08: not used, and not taken again this plugging.
    c = (yk_board_cal_t){0};
    CHECK(cal_n(&c, &t, 30000, 8, true, 4400, 7, 4000, &k) == YK_BOARD_CAL_OUT_OF_RANGE && k == 11000);
    CHECK(!yk_board_cal_k_ok(k) && c.done);
    CHECK(cal_n(&c, &t, 30000, 8, true, 4368, 7, 4200, &k) == YK_BOARD_CAL_NONE);
    c = (yk_board_cal_t){0};
    CHECK(cal_n(&c, &t, 30000, 8, true, 3600, 7, 4000, &k) == YK_BOARD_CAL_OUT_OF_RANGE);  // 0.90
    // The median: one odd reading among the eight does not move it.
    c = (yk_board_cal_t){0};
    for (int i = 0; i < 8; i++) r = yk_board_cal_feed(&c, t += 30000, true, i == 3 ? 4500 : 4368, 7, 4200, &k);
    CHECK(r == YK_BOARD_CAL_READY && k == 10400);
    // Writes: 0.3 % off and over.
    CHECK(!yk_board_cal_should_write(10000, 10029) && yk_board_cal_should_write(10000, 10030) &&
          yk_board_cal_should_write(10000, 9970) && !yk_board_cal_should_write(10000, 9971));
    // Applied: 1 is as before; a k not believable is taken as 1.
    CHECK(yk_board_cal_apply(4200, YK_BOARD_CAL_ONE) == 4200 && yk_board_cal_apply(4200, 10400) == 4368);
    CHECK(yk_board_cal_apply(4200, 12000) == 4200 && yk_board_cal_apply(4200, 0) == 4200);
    CHECK(yk_board_cal_k_ok(9200) && yk_board_cal_k_ok(10800) && !yk_board_cal_k_ok(9199) && !yk_board_cal_k_ok(10801));
}

// A pretend SW6106 for the 0x3A steps: one register, reads that may fail, a write that may fail or not stick.
typedef struct {
    uint8_t reg3a;
    int reads, writes;
    bool read_fails, write_fails, write_ignored;
    uint8_t last_reg;
} fake_chip_t;

static int fake_read(void *ctx, uint8_t reg, uint8_t *value) {
    fake_chip_t *f = ctx;
    f->reads++;
    f->last_reg = reg;
    if (f->read_fails) return -1;
    *value = f->reg3a;
    return 0;
}

static int fake_write(void *ctx, uint8_t reg, uint8_t value) {
    fake_chip_t *f = ctx;
    f->writes++;
    f->last_reg = reg;
    if (f->write_fails) return -1;
    if (!f->write_ignored) f->reg3a = value;
    return 0;
}

static void test_charge_limit(void) {
    // Bits 5-3 of 0x3A: the two snapshots (docs/delivery/2026-10-31-battery-display.md 3).
    CHECK(yk_board_charge_5v_ma(0xA3) == 2500 && yk_board_charge_5v_ma(0x83) == 500);
    CHECK(yk_board_charge_5v_ma(0x00) == 500 && yk_board_charge_5v_ma(0x38) == 3500 && yk_board_charge_5v_ma(0x30) == 3200);
    CHECK(yk_board_charge_5v_lowest(0xA3) == 0x83 && yk_board_charge_5v_lowest(0xFF) == 0xC7);
    // Already at 0.5 A (the old Tikpal snapshot): read once, nothing written.
    fake_chip_t f = {.reg3a = 0x83};
    yk_charge_limit_t c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_ALREADY && c.before == 0x83 && c.wrote == -1 && c.after == -1);
    CHECK(f.reads == 1 && f.writes == 0 && f.reg3a == 0x83);
    // The default 2.5 A (the second test device): written once with only bits 5-3 changed, read back.
    f = (fake_chip_t){.reg3a = 0xA3};
    c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_SET && c.before == 0xA3 && c.wrote == 0x83 && c.after == 0x83);
    CHECK(f.reads == 2 && f.writes == 1 && f.reg3a == 0x83 && f.last_reg == YK_BOARD_CHARGE_REG);
    // The high-voltage current and the temperature loop stay as read.
    f = (fake_chip_t){.reg3a = 0x7D};  // 3.7 A HV, 3.5 A at 5 V, 85 C
    c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_SET && f.reg3a == 0x45 && (f.reg3a & 0xC7) == (0x7D & 0xC7));
    // Read back as something else: one write, no retry, mismatch.
    f = (fake_chip_t){.reg3a = 0xA3, .write_ignored = true};
    c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_MISMATCH && c.wrote == 0x83 && c.after == 0xA3 && f.writes == 1);
    // The write not acknowledged: no read back, no retry.
    f = (fake_chip_t){.reg3a = 0xA3, .write_fails = true};
    c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_WRITE_FAILED && c.after == -1 && f.writes == 1 && f.reads == 1);
    // The chip does not answer: nothing written.
    f = (fake_chip_t){.reg3a = 0xA3, .read_fails = true};
    c = yk_board_charge_limit(fake_read, fake_write, &f);
    CHECK(c.result == YK_CHARGE_NO_READ && c.before == -1 && f.writes == 0);
    CHECK(strcmp(yk_board_charge_result_name(YK_CHARGE_SET), "set") == 0 &&
          strcmp(yk_board_charge_result_name(YK_CHARGE_ALREADY), "already") == 0 &&
          strcmp(yk_board_charge_result_name(YK_CHARGE_NO_READ), "no_read") == 0 &&
          strcmp(yk_board_charge_result_name(YK_CHARGE_WRITE_FAILED), "write_failed") == 0 &&
          strcmp(yk_board_charge_result_name(YK_CHARGE_MISMATCH), "mismatch") == 0);
}

static void test_speaker(void) {
    const board_speaker_t *s = board_speaker();
    CHECK(s->ceiling_dbfs == -2.0f && s->voice_hp_hz == 800.0f);  // the top the owner chose by ear
    CHECK(board_speaker_codec_vol(0) == 0 && board_speaker_voice_boost_db(0) == 0);  // muted: nothing raised
    CHECK(board_speaker_codec_vol(10) == 100 && board_speaker_voice_boost_db(10) == 20.0f);
    CHECK(board_speaker_codec_vol(1) == 68 && board_speaker_voice_boost_db(1) == 10.0f);
    for (int v = 1; v < 10; v++) {
        CHECK(board_speaker_codec_vol(v + 1) > board_speaker_codec_vol(v));
        CHECK(board_speaker_voice_boost_db(v + 1) > board_speaker_voice_boost_db(v));
    }
    // Out of range: taken to the ends.
    CHECK(board_speaker_codec_vol(-3) == 0 && board_speaker_codec_vol(14) == 100);
    CHECK(board_speaker_voice_boost_db(-3) == board_speaker_voice_boost_db(0));
    CHECK(board_speaker_voice_boost_db(14) == 20.0f);
}

int main(void) {
    test_speaker();
    test_battery_display();
    test_battery_cal();
    test_charge_limit();
    test_font_pack();
    test_battery();
    test_battery_adc_and_prefs();
    test_round_area();
    test_touch_point();
    test_audio_rates();
    test_rtc_regs();
    test_rtc_ctl();
    printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "ok", checks, failures);
    return failures ? 1 : 0;
}
