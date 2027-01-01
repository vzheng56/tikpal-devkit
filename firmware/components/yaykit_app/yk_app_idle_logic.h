// An extension's screen and its way back to Yay when nobody uses it (熄屏全系统统一 2, Yay 0.3.5 · kit 1.17;
// docs/delivery/2026-12-08-熄屏统一和深睡间隔.md 2): pure C, host tested (test/run.sh). yk_app_idle.c runs it from an LVGL
// timer every YK_IDLE_TICK_MS; yaykit_app.h has what an app calls (yk_app_screen_off(), yk_app_keep_awake() ...).
// Private.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YK_IDLE_TICK_MS 100       // the framework looks this often: what an app asked is done within it
#define YK_APP_IDLE_HOME_S 1800   // nobody used it this long (and the rest): back to Yay, which may then sleep
                                  // (Yay's IDLE_BACK_MIN_S, yay_run.c; its doze's 30 minutes)
// Sound playing through the shared audio (yaykit_speak's voice or sounds), BOSS-2 12-09: never home while it sounds
// (within YK_IDLE_AUDIO_MAX_MS of the last real use); a stretch of it, gaps under YK_IDLE_AUDIO_GAP_MS one stretch,
// puts home's 30 minutes after its end once it was YK_IDLE_AUDIO_MIN_MS or more (a chime or a reminder's beep puts
// nothing off but its own tenths of a second). The microphones open (yaykit_audio) are keep_awake, with no such end:
// opened, it records.
#define YK_IDLE_AUDIO_MIN_MS 5000
#define YK_IDLE_AUDIO_GAP_MS 2000
#define YK_IDLE_AUDIO_MAX_MS 7200000    // with nothing else keeping it, home this long after the last real use at the
                                        // latest, sounding or not (an app that plays on for good says keep_awake)

typedef enum {
    YK_IDLE_NONE,
    YK_IDLE_OFF,   // the screen goes dark now (the fade, then the panel asleep)
    YK_IDLE_ON,    // ... lit now
    YK_IDLE_HOME,  // back to Yay, intent "idle" with {"idleS": idle_s}
} yk_idle_do_t;

typedef struct {
    bool lit;            // the framework's view of the screen
    int64_t input_ms;    // the last use: a key, yk_app_input(), yk_app_screen_on(), the cable pulled, the system's
                         // own (the ring, the pull-down ...); touches are LVGL's (yk_idle_in_t.touch_idle_ms)
    int64_t dark_ms;     // when it went dark (-1 lit)
    bool usb_known, usb; // the last reading's
    bool home;           // YK_IDLE_HOME was said: leaving takes it from there (yk_idle_home_failed if it could not)
    bool wake;           // a key woke it (yk_idle_wake): lit at the next tick
    bool awake;          // keep_awake at the last tick
    int64_t awake_end_ms;  // when keep_awake last ended (0 never): back to Yay counts from it too (BOSS-2 12-09)
    bool play;           // a stretch of sound going on (sounding now, or a gap under YK_IDLE_AUDIO_GAP_MS since) ...
    int64_t play_since_ms;   // ... from when
    int64_t play_last_ms;    // ... the last tick it sounded
    int64_t audio_end_ms;    // when the last stretch of YK_IDLE_AUDIO_MIN_MS or more ended (0 never)
    int64_t home_after_ms; // no going back to Yay before this: leaving failed (yk_idle_home_failed's backoff)
    int home_fails;      // ... in a row
} yk_idle_t;

/** What the device side reads each tick. */
typedef struct {
    int64_t now_ms;
    int64_t touch_idle_ms;  // LVGL's lv_display_get_inactive_time(): since the last touch (or trigger_activity)
    int screen_off_s;       // yk_app_screen_off_s(): the shared time, the battery's cap, 0 never (set so, or kept on)
    bool keep_on;           // yk_app_keep_screen_on() or the ring's 应用码 up: a use each tick, so never dark, never home
                            // while on, and the screen-off time from its end
    bool keep_awake;        // yk_app_keep_awake(), or the microphones open (yaykit_audio): no use (dark as ever),
                            // but never home while on, and home's 30 minutes from its end
    bool playing;           // a voice or sounds playing (yaykit_speak): see YK_IDLE_AUDIO_*
    bool own_screen;        // yk_app_config_t.own_screen: the app darkens the screen itself; home by the time alone
    bool usb_known, usb;    // the battery's last reading (yk_app_power.c)
    bool rules;             // yk_pref/idle_rules is BOARD_IDLE_RULES_035: home only then
    bool system_up;         // the app ring, 「回到主屏幕说？」, the 应用码 or the folders' question: lit, in use
    bool panel_asleep;      // board_display_asleep()
    bool fading;            // the framework's own fade out is under way (the panel is not asleep yet)
    bool off_asked;         // yk_app_screen_off() since the last tick
    bool on_asked;          // yk_app_screen_on() since the last tick (it wins over off_asked)
    bool key_down;          // the side key is pressed now (yk_dark_keys_t.pressed): a long hold is a use all along
    bool leaving;           // leaving already, or the battery's sleep: nothing more
} yk_idle_in_t;

typedef struct {
    yk_idle_do_t act;
    const char *why;    // the log's: "rest", "app", "system", "touch", "key", "panel", "idle"
    int idle_s;         // YK_IDLE_HOME: seconds since the last real use (>= YK_APP_IDLE_HOME_S; more when something
                        // kept it at work meanwhile), Yay's idleS
    int64_t idle_ms;    // since the last use, for the log
} yk_idle_out_t;

#define YK_IDLE_HOME_RETRY_MS {5000, 30000, 300000}  // leaving failed: home again after these (the last from then on)

void yk_idle_init(yk_idle_t *s, int64_t now_ms);
/** Going back to Yay did not happen (a slot being written, no room for the task, the slot not booted): asked again
 *  after a backoff (YK_IDLE_HOME_RETRY_MS), and meanwhile all is as before it (a key wakes it). */
void yk_idle_home_failed(yk_idle_t *s, int64_t now_ms);
/** The brightness to light it at again: the panel's as it went dark (`before`, 0 not known: the shared `shared`), at
 *  most `cap` while the battery is low (`low`). An app's own (a night light's, a breath's night) comes back as it was. */
int yk_idle_lit_level(int before, int shared, bool low, int cap);
/** A use: a key, yk_app_input(). Lights nothing by itself (yk_idle_wake does). */
void yk_idle_input(yk_idle_t *s, int64_t now_ms);
/** A key woke it (yk_dark_key said so): a use, and lit at the next tick. */
void yk_idle_wake(yk_idle_t *s, int64_t now_ms);
/** Every YK_IDLE_TICK_MS. At most one thing to do; lit/dark already as it says. */
yk_idle_out_t yk_idle_tick(yk_idle_t *s, const yk_idle_in_t *in);

// ---------------------------------------------------------------- the side key while the framework has it dark

/** A press while dark is the screen's, not the app's (BOSS-2 12-08 15:5x; #3628 2): its DOWN is held back. The driver's
 *  HOLD (the app's hold_ms, 300 by default) makes it a hold: lit, and the app gets the DOWN it missed, then the HOLD,
 *  then the rest as ever (an app that talks can be held while dark). Let go before that, it was a press to light it:
 *  lit, and its DOWN and UP go nowhere, and so does its TAP whenever it comes: with delay_tap the driver sends it only
 *  once no double click can follow, after the next press's DOWN even (DOWN1 UP1 DOWN2 TAP1 HOLD2: BOSS-2 12-09). A DOUBLE
 *  or a HOLD means that TAP never comes. A DOUBLE is the ring's, as ever. An app with own_screen gets everything (the
 *  caller does not ask). */
typedef enum {
    YK_DARK_PASS,       // as ever: route it
    YK_DARK_EAT,        // nobody's
    YK_DARK_EAT_WAKE,   // nobody's, and light the screen (yk_idle_wake)
    YK_DARK_HELD_WAKE,  // light the screen; route the held DOWN (yk_dark_keys_t.down) first, then this one
} yk_dark_do_t;

typedef struct {
    bool pressed;        // the key is down now (any press, dark or lit)
    bool held;           // a press that began dark goes on, its DOWN held back
    int64_t down_ms;     // ... its DOWN's at_ms
    bool eat_tap;        // a short press lit it: its TAP, still to come (delay_tap), is nobody's
} yk_dark_keys_t;

void yk_dark_keys_init(yk_dark_keys_t *k);
/** Leaving failed: whatever a press was in the middle of is over (its UP may have gone while leaving had the key). */
void yk_dark_keys_reset(yk_dark_keys_t *k);
/** `type`: yk_key_event_type_t (YK_KEY_DOWN 1, HOLD 2, UP 3, TAP 4, DOUBLE 5); `dark`: the framework has the screen
 *  dark now (and the app does not own it). */
yk_dark_do_t yk_dark_key(yk_dark_keys_t *k, bool dark, int type, int64_t at_ms);

const char *yk_idle_do_name(yk_idle_do_t d);

#ifdef __cplusplus
}
#endif
