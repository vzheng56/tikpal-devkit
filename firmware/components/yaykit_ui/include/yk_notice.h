// The same notices in every app (round-screen spec 9): the page stays, only Yay's pose and one short line change.
// No pop-ups. Offline features (timers, games, breathing) show nothing about the network at all.
//
//   CONNECTING    Yay waits, the rim turns sage; after 2 s "正在连接… / Connecting…" (a quick reconnect shows no
//                 words; before 0.1.13 the arc was ink3 and there were no words). Yay records a hold meanwhile and
//                 sends it once connected (connecting delivery doc B); yaykit_talk does not yet (a hold ends NO_NET)
//   OFFLINE       after 30 s of not connecting (45 s before 0.1.13; Yay's grace): "回 Tikpal 设置网络 / Set up
//                 Wi-Fi in Tikpal"
//   NOT_ADDED     "先在 Tikpal App 里添加 / Add me in the Tikpal app first"
//   NO_CREDITS    "今天的点数用完了 / Out of points today" (offline features go on)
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
