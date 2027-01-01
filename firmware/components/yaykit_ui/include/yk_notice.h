// The same notices in every app (round-screen spec 9): the page stays, only Yay's pose and one short line change.
// No pop-ups. Offline features (timers, games, breathing) show nothing about the network at all.
//
//   CONNECTING    Yay waits, the rim turns sage; after 2 s "正在连接… / Connecting…" (a quick reconnect shows no
//                 words; before 0.1.13 the arc was ink3 and there were no words). Yay records a hold meanwhile and
//                 sends it once connected (connecting delivery doc B); yaykit_talk does not yet (a hold ends NO_NET)
//   OFFLINE       after 30 s of not connecting (45 s before 0.1.13; Yay's grace): "回 Tikpal 设置网络 / Set up
//                 Wi-Fi in Tikpal"
//   NOT_ADDED     "先在 Tikpal App 里添加 / Add me in the Tikpal app first"
//   NO_CREDITS    "点数用完了 / Out of points" (offline features go on). Not 「今天」 since 点数周清 (2026-12-14 方案第八节):
//                 the points come back weekly. An app that has the platform's resetAt says when, as the override:
//                 yk_notice_no_credits() gives 「点数用完了，周四恢复」 (below; before 12-14 「今天的点数用完了」)
//   NOT_HEARD     help: "再说一次？ / Say it again?"
//   BUSY          help: "等一下再试 / Try again soon" (the app retries once by itself)
//   BLOCKED       help: "换个话题吧 / Let's try something else"
//   BATTERY_LOW   at 15 % and again at 10 %, once each a discharge: one amber flash of the rim, not while charging.
//                 The spec's row has no text: an app that shows the line (round-screen spec 9 since P25) passes it as
//                 the override, 「电量 15%，记得充电」 (the main firmware draws the same on its own rim)
//   VOICE_CONSENT Yay waits: "先在 App 里同意用语音 / Agree to voice in the app" (yaykit.notice.voiceConsent; 两套部署 ·
//                 语音单独同意 V3): a turn the user held to talk was refused because the account has not agreed to
//                 voice yet (yaykit_talk's YK_TALK_VOICE_CONSENT: an OPERATION_NOT_ALLOWED with consent "voice"). A
//                 turn's notice like NOT_HEARD: not retried, shown again if the next hold is refused again, gone once a
//                 turn of the user's is heard (stt.final). Only a side that asks voice sends it (not overseas)
//
// Which one, when more than one applies (delivery doc 2026-11-22 语音同意 5.5): NOT_ADDED (no session at all), then the
// network's (CONNECTING, OFFLINE: no session), then VOICE_CONSENT (the platform holds a turn's voice first), then
// NO_CREDITS (asked after the consent), then NOT_HEARD, BUSY, BLOCKED. One at a time on the line: the later replaces
// the one before, as the apps do today (a turn ends for one reason only; the network's and NOT_ADDED are the app's own
// net_notice over a turn's).
//
// Wording may change for the audience, not the meaning (Homework Buddy says 「今天问够啦」 to a child): pass it as
// the override. Call under board_lock().
//
// Where the line is (总策划 2026-11-22, round-screen spec 9): YK_NOTICE_Y in every app, the lowest height where one line
// holds the widest notice in any of the four languages with 8 px to spare on each side, both edges of its line box
// inside the content circle (yaykit_ui/test/test_words_fit.c works it out). Never smaller words nor two lines: a wider
// notice moves the line up. It sits where an app's subtitles or translation are: when the line's words show, the app
// fades those out and does not bring them back (the language buddy, Face to Face).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"
#include "yk_rim.h"
#include "yk_yay.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    YK_NOTICE_NONE = 0,
    YK_NOTICE_CONNECTING,
    YK_NOTICE_OFFLINE,
    YK_NOTICE_NOT_ADDED,
    YK_NOTICE_NO_CREDITS,
    YK_NOTICE_NOT_HEARD,
    YK_NOTICE_BUSY,
    YK_NOTICE_BLOCKED,
    YK_NOTICE_BATTERY_LOW,
    YK_NOTICE_VOICE_CONSENT,  // 两套部署 · 语音单独同意 V3: only added to, after the ones before
    YK_NOTICE_COUNT,
} yk_notice_t;

typedef struct {
    yk_yay_pose_t pose;   // Yay's pose for it (READY = "waits")
    yk_rim_mode_t rim;    // CONNECTING turns the rim, BATTERY_LOW flashes it; OFF = leave the rim alone
    const char *zh, *en;  // the line; NULL = no text
    bool retry_once;      // BUSY: the app tries again once by itself
} yk_notice_spec_t;

/** The spec's row. NONE and out of range: an empty row. Its zh and en stay as they were; the line shown is
 *  yk_notice_text's. */
const yk_notice_spec_t *yk_notice_spec(yk_notice_t notice);
/** The notice's line in the screens' language (yaykit_strings, all four; Yay 0.1.19): Chinese when not `english`, else
 *  the screens' language unless that is Chinese, else English. NULL: no text (NONE, BATTERY_LOW, out of range). */
const char *yk_notice_text(yk_notice_t notice, bool english);

/** When the account's points come back (点数周清, docs/delivery/2026-12-14-点数周清方案.md 第八节): the platform's
 *  resetAt (CREDITS_EXHAUSTED's error, hello.ok's and /me's credits) against the clock, by the calendar of the zone the
 *  device's clock goes by. Weekly now, at Beijing's midnight on the weekday the account was made; daily on a platform
 *  from before, where it comes out TOMORROW by itself: right on either. Added (YK_API_LEVEL stays). */
typedef enum {
    YK_CREDITS_BACK_UNKNOWN = 0,  // no resetAt, not a time, passed, over a week on, or no clock yet: 「点数用完了」 only
    YK_CREDITS_BACK_TODAY,        // later today: a zone west of Beijing, before the hour Beijing's midnight is there
    YK_CREDITS_BACK_TOMORROW,     // the next day: in Beijing's zone, whenever it is less than 24 hours away
    YK_CREDITS_BACK_ON,           // on the weekday `wday`, two to six days on (「周四恢复」)
    YK_CREDITS_BACK_IN_A_WEEK,    // seven days on: today's weekday next week (run out on the day they came back)
} yk_credits_back_t;

#define YK_CREDITS_ZONE_BEIJING 480        // minutes east of UTC: the zone the platform resets in, and the fallback
#define YK_CREDITS_CLOCK_SET_S 1735689600  // 2025-01-01T00:00Z: a clock before it was never set

/** The platform's resetAt ("2026-12-17T16:00:00.000Z", or with an offset: "…+08:00") in Unix seconds; 0 when NULL,
 *  "" or not such a time. */
int64_t yk_credits_reset_s(const char *reset_at);
/** When they come back: `reset_s` against `now_s`, both Unix seconds, by the calendar `zone_min` minutes east of UTC.
 *  `*wday` (may be NULL) is the weekday they come back on, 0 Sunday to 6 Saturday (-1 when UNKNOWN). Pure. */
yk_credits_back_t yk_credits_back(int64_t reset_s, int64_t now_s, int zone_min, int *wday);
/** Its words in the language (as yk_notice_text: Chinese when not `english`, else the screens' language unless that is
 *  Chinese, else English) into `out`: with `notice` the app notice's one line (「点数用完了，周四恢复」; UNKNOWN
 *  「点数用完了」), else the line Yay's home screen has under its 「点数用完了」 (「周四恢复」; UNKNOWN ""). Returns
 *  `out`. */
const char *yk_credits_back_words(yk_credits_back_t when, int wday, bool notice, bool english, char *out, size_t size);
/** The zone the device's clock goes by, minutes east of UTC: the shared one the main firmware writes
 *  (board_pref_tz_offset, the account's), else Beijing's (YK_CREDITS_ZONE_BEIJING). Reads NVS. */
int yk_credits_zone_min(void);
/** NO_CREDITS's line with when the points come back, now (time()) in yk_credits_zone_min(): yk_notice_show's override
 *  for an app that has the resetAt (yaykit_talk's END `reset_at`, /me's `reset_at`). NULL or "": 「点数用完了」. */
const char *yk_notice_no_credits(const char *reset_at, bool english, char *out, size_t size);

#define YK_NOTICE_OFFLINE_AFTER_MS 30000  // Yay's grace too (YAY_CONNECT_GRACE_MS); 45000 before 0.1.13
#define YK_NOTICE_CONNECTING_WORDS_MS 2000  // CONNECTING's line fades in this long after it shows (yk_notice_show)

/** Network notices from the connection's state: CONNECTING while it tries, OFFLINE after 30 s of trying, NONE when
 *  connected. Pure; feed it whenever the state may have changed. */
typedef struct {
    int64_t trying_since_ms;  // 0: connected
} yk_notice_net_t;
yk_notice_t yk_notice_net(yk_notice_net_t *net, bool connected, int64_t now_ms);

typedef struct yk_notice_line yk_notice_line_t;

/** The line's height (yk_notice_create's `y`): its label's top is at y - 18 (YK_NOTICE_TOP) and its line box is the
 *  shared font's own line height at 18 px (Noto Sans SC: 1.448 em, truncated), so it takes y 322..348. Here one line
 *  holds Spanish 「Primero agrégame en la app Tikpal」 (310 px) with 8 px each side; before 2026-11-22 the default
 *  was 360 and the language buddy and Face to Face had 404, where the widest did not fit. Keep 322..348 clear. */
#define YK_NOTICE_Y 340
#define YK_NOTICE_LINE_H 26
#define YK_NOTICE_TOP (YK_NOTICE_Y - 18)
#define YK_NOTICE_BOTTOM (YK_NOTICE_TOP + YK_NOTICE_LINE_H)

/** The line at `y` (YK_NOTICE_Y, which 0 also means; see there) in `parent`, ink2 18 px, one line as wide as the
 *  circle allows there (at most 400), fading 150 ms. */
yk_notice_line_t *yk_notice_create(lv_obj_t *parent, int y);
/** Shows a notice: Yay's pose (when `yay` is given), the rim (when `rim` is given), the line (the override when
 *  not NULL, else the spec's text in the language). NONE clears the line and leaves Yay and the rim as they are.
 *  CONNECTING's line comes YK_NOTICE_CONNECTING_WORDS_MS later (the rim at once), so that a quick reconnect only
 *  turns the rim; anything shown meanwhile takes its place. */
void yk_notice_show(yk_notice_line_t *line, yk_notice_t notice, yk_yay_t *yay, yk_rim_t *rim, const char *override,
                    bool english);
yk_notice_t yk_notice_current(const yk_notice_line_t *line);

#ifdef __cplusplus
}
#endif
