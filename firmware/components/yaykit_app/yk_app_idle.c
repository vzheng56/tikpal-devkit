// An extension's screen and its way back to Yay when nobody uses it, the device side (熄屏全系统统一 2, Yay 0.3.5 · kit
// 1.17; docs/delivery/2026-12-08-熄屏统一和深睡间隔.md 2). The rules are pure and host tested (yk_app_idle_logic.h).
//
// From yk_app_ready(), in an extension with a display: an LVGL timer every YK_IDLE_TICK_MS (the LVGL task, the board
// lock held) reads what the rules need and does what they say: the screen faded out and put to sleep as Yay does
// (yay_ui.c: 240 ms down, the panel asleep; woken, 160 ms up), the app told (yk_app_on_screen), and back to Yay with
// intent "idle". What an app asks (yk_app_screen_off/on, yk_app_keep_awake) is only noted, from any task, locked or not
// (BOSS-2 12-08 15:4x): the timer does it. The side key while dark goes through yk_app_idle_key() first
// (yk_app_ring.c). No task of ours stays: going home makes one and it does not come back.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sdkconfig.h"
#include "yaykit_app.h"
#include "yk_app_idle_logic.h"
#include "yk_app_ring.h"

static const char *TAG = "yk_idle";

// What plays or listens through the shared audio counts as yk_app_keep_awake by itself (BOSS-2 12-09 ⑧: an app that
// plays in the dark and never said so would be sent back to Yay after 30 minutes). Weak: a firmware without
// yaykit_speak or yaykit_audio has none of it, and nothing of theirs is linked for it.
bool yk_speak_busy(void) __attribute__((weak));
int yk_sfx_active(void) __attribute__((weak));
bool yk_audio_running(void) __attribute__((weak));

#define SCREEN_OFF_MS 240   // Yay's (yay_ui.c)
#define SCREEN_ON_MS 160
#define HOME_STACK 4096     // yk_return_home_with: its record (malloc) and NVS, then leaving's own task
#define HELD_LIT_MS 300     // a hold that lights it: the app hears it once the panel is on, this long at most

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static yk_idle_t s_idle;           // s_mux (the timer, and the key task's and the app's uses)
static yk_dark_keys_t s_keys;      // s_mux
static bool s_dark_keys;           // s_mux: the framework has the screen dark and the app does not own it
static bool s_off_asked, s_on_asked;  // s_mux: yk_app_screen_off / _on since the last tick
static volatile bool s_keep_awake;
static volatile bool s_running;    // the timer is up
static TaskHandle_t volatile s_lvgl_task;  // the task the timer runs in (LVGL's), from its first tick
static bool s_fading;              // LVGL task: our fade out is under way
static int s_fade;                 // the fade's lv_anim variable
static int s_lit_level;            // LVGL task: the panel's brightness as our fade out began (0 not known)
static bool s_playing, s_listening;  // LVGL task: the shared audio at the last tick (for the log)
static int64_t s_audio_said_ms;      // ... its last line
static unsigned s_audio_changes;     // ... changes since
static yk_app_screen_fn s_screen_fn;
static void *s_screen_ctx;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---------------------------------------------------------------- what an app asks (any task)

void yk_app_screen_off(void) {
    taskENTER_CRITICAL(&s_mux);
    s_off_asked = true;
    taskEXIT_CRITICAL(&s_mux);
}

void yk_app_screen_on(void) {
    taskENTER_CRITICAL(&s_mux);
    s_on_asked = true;
    taskEXIT_CRITICAL(&s_mux);
}

void yk_app_keep_awake(bool on) {
    if (on != s_keep_awake) printf("YAY_APP screen keep_awake=%d\n", on);
    s_keep_awake = on;
}

void yk_app_on_screen(yk_app_screen_fn fn, void *ctx) {
    taskENTER_CRITICAL(&s_mux);
    s_screen_ctx = ctx;
    s_screen_fn = fn;
    taskEXIT_CRITICAL(&s_mux);
}

void yk_app_idle_input(void) {
    if (!s_running) return;
    const int64_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    yk_idle_input(&s_idle, now);
    taskEXIT_CRITICAL(&s_mux);
}

void yk_app_idle_leave_failed(void) {
    if (!s_running) return;
    const int64_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    yk_dark_keys_reset(&s_keys);  // a press's UP may have gone while leaving had the key: none is going on now
    const bool was_home = s_idle.home;
    if (was_home) yk_idle_home_failed(&s_idle, now);  // again after a backoff; a key wakes it meanwhile
    const int64_t after = s_idle.home_after_ms - now;
    const int fails = s_idle.home_fails;
    taskEXIT_CRITICAL(&s_mux);
    if (was_home) printf("YAY_APP idle home failed again_in_ms=%lld fails=%d\n", (long long)after, fails);
}

yk_dark_do_t yk_app_idle_key(const yk_key_event_t *ev, int64_t *down_ms) {
    if (!s_running) return YK_DARK_PASS;  // Yay, the recovery, no display, or before yk_app_ready(): as ever
    const int64_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    const yk_dark_do_t d = yk_dark_key(&s_keys, s_dark_keys, ev->type, ev->at_ms);
    if (d == YK_DARK_EAT_WAKE || d == YK_DARK_HELD_WAKE) {
        yk_idle_wake(&s_idle, now);
        s_dark_keys = false;  // the rest of this press, and the next, as lit (the timer lights it within a tick)
    }
    *down_ms = s_keys.down_ms;
    taskEXIT_CRITICAL(&s_mux);
    int waited = 0;
    if (d == YK_DARK_HELD_WAKE) {
        // The app hears this hold (its DOWN, then the HOLD) only once the panel is on: the timer lights it within a
        // tick (screen_on). An app that looks at board_display_asleep() when its key comes would else take the hold for
        // the press that lights it, and use it up so (the template did, on device 1 12-09: TEMPLATE_SCREEN on, no
        // TEMPLATE_RESET). Not in the LVGL task, which is the one to light it: there no waiting.
        while (board_display_asleep() && waited < HELD_LIT_MS && xTaskGetCurrentTaskHandle() != s_lvgl_task) {
            vTaskDelay(pdMS_TO_TICKS(10));
            waited += 10;
        }
    }
    if (d == YK_DARK_HELD_WAKE)
        printf("YAY_APP screen key=%d wakes_held lit=%d waited_ms=%d\n", ev->type, !board_display_asleep(), waited);
    else if (d != YK_DARK_PASS)
        printf("YAY_APP screen key=%d %s\n", ev->type, d == YK_DARK_EAT ? "eaten" : "wakes");
    return d;
}

// ---------------------------------------------------------------- the screen (the LVGL task, lock held)

static void fade_exec(void *var, int32_t v) {
    (void)var;
    board_brightness_set(v);  // in the LVGL task: the panel's SPI is free between frames
}

static void faded(lv_anim_t *a) {
    (void)a;
    if (!s_fading) return;
    s_fading = false;
    // Lit meanwhile (a touch, a key): screen_on took it from here. The battery's sleep or leaving began during the fade:
    // their page is theirs to show (yk_app_power.c lights it), not ours to put out.
    if (!s_idle.lit && !yk_app_power_sleeping() && !yk_app_leaving()) board_display_sleep();
    printf("YAY_APP screen dark at=%lld\n", (long long)now_ms());
}

static bool s_told_lit = true;  // LVGL task: what the app last heard (it starts lit)

static void tell(bool lit) {
    if (lit == s_told_lit) return;  // a fade up cut short by the next fade out: no `false` twice, nor a `true` unseen
    s_told_lit = lit;
    taskENTER_CRITICAL(&s_mux);
    const yk_app_screen_fn fn = s_screen_fn;
    void *ctx = s_screen_ctx;
    taskEXIT_CRITICAL(&s_mux);
    if (fn) fn(lit, ctx);  // the LVGL task, the lock held: no waiting, no network, no flash (yaykit_app.h)
}

/** Lit up whole: now the app hears of it, so that a brightness it sets in on_screen(true) is the one that stays. */
static void brightened(lv_anim_t *a) {
    (void)a;
    printf("YAY_APP screen lit at=%lld level=%d\n", (long long)now_ms(), board_brightness_get());
    tell(true);
}

static void fade(int to, uint32_t ms, bool out) {
    lv_anim_delete(&s_fade, fade_exec);  // turned back halfway: from where it got to
    const int from = board_brightness_get() > 0 ? board_brightness_get() : 0;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_fade);
    lv_anim_set_exec_cb(&a, fade_exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, out ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, out ? faded : brightened);
    lv_anim_start(&a);
}

static void screen_off(const yk_idle_out_t *o) {
    if (yk_app_sheet_is_open()) yk_app_sheet_close("idle");  // the pull-down left open is folded away first
    if (!s_fading && board_brightness_get() > 0) s_lit_level = board_brightness_get();  // the app's own, to come back to
    s_fading = true;
    fade(0, SCREEN_OFF_MS, true);
    printf("YAY_APP screen off why=%s idle_ms=%lld\n", o->why, (long long)o->idle_ms);
    tell(false);
}

static void screen_on(const yk_idle_out_t *o) {
    s_fading = false;
    if (board_display_asleep()) board_display_wake(0);  // on at 0, the fade brings it up; the next frame drawn whole
    // Back to the panel's brightness from before (a night light's own, not the shared one), capped while low; the app
    // hears of it once it is up (brightened).
    const int level = yk_idle_lit_level(s_lit_level, yk_app_brightness(), yk_app_battery_low(), YK_POWER_BRIGHTNESS_MAX);
    fade(level, SCREEN_ON_MS, false);
    printf("YAY_APP screen on why=%s level=%d\n", o->why, level);
}

// ---------------------------------------------------------------- back to Yay

static void home_task(void *arg) {
    const int idle_s = (int)(intptr_t)arg;
    char params[32];
    snprintf(params, sizeof(params), "{\"idleS\":%d}", idle_s);
    // The key is ours from here, as the ring's way out takes it (yk_app_ring.c leave()): the app's wrap-up gets no
    // press, nor a DOWN given back, nor a ring. Then the wrap-up, the record for Yay (intent "idle": it starts dark,
    // its doze counting from this idle) and the restart: yk_return_home_with does it all and returns only when it could
    // not, and then everything is as before (yaykit_app.c left(): yk_app_idle_leave_failed, the backoff).
    yk_app_ring_leaving(true);
    const esp_err_t err = yk_return_home_with("idle", params);
    printf("YAY_APP idle home not=%s\n", esp_err_to_name(err));
    yk_app_ring_leaving(false);
    yk_app_idle_leave_failed();  // when left() did not (refused before the wrap-up): the same, once
    vTaskDelete(NULL);
}

static void go_home(int idle_s) {
    printf("YAY_APP idle home idle_s=%d\n", idle_s);
    if (xTaskCreate(home_task, "yk_idle_home", HOME_STACK, (void *)(intptr_t)idle_s, 5, NULL) == pdPASS) return;
    ESP_LOGW(TAG, "no room for going home");
    yk_app_idle_leave_failed();  // again after the backoff, not at every tick
}

// ---------------------------------------------------------------- the timer

/** The shared audio: a voice or sounds playing (`playing`), the microphones open (`listening`), each only where it is
 *  linked. Its log at most a line a minute, with how often it changed meanwhile (an app full of short sounds). */
static void audio_now(bool *playing, bool *listening) {
    *playing = (yk_speak_busy && yk_speak_busy()) || (yk_sfx_active && yk_sfx_active() > 0);
    *listening = yk_audio_running && yk_audio_running();
    if (*playing == s_playing && *listening == s_listening) return;
    s_playing = *playing, s_listening = *listening;
    s_audio_changes++;
    const int64_t now = now_ms();
    if (s_audio_said_ms && now - s_audio_said_ms < 60000) return;
    printf("YAY_APP screen audio playing=%d listening=%d changes=%u\n", *playing, *listening, s_audio_changes);
    s_audio_said_ms = now;
    s_audio_changes = 0;
}

static void tick(lv_timer_t *t) {
    (void)t;
    s_lvgl_task = xTaskGetCurrentTaskHandle();  // yk_app_idle_key: a hold that lights it waits for this task, not in it
    bool playing = false, listening = false;
    audio_now(&playing, &listening);
    yk_idle_in_t in = {
        .now_ms = now_ms(),
        .touch_idle_ms = (int64_t)lv_display_get_inactive_time(NULL),
        .screen_off_s = yk_app_screen_off_s(),
        .keep_on = yk_app_keep_on_now(),
        .keep_awake = s_keep_awake || listening,  // opened, the microphones record: at work, with no end (BOSS-2 12-09)
        .playing = playing,
        .own_screen = yk_app_own_screen(),
        .rules = yk_app_idle_rules(),
        .system_up = yk_app_ring_system_up(),
        .panel_asleep = board_display_asleep(),
        .fading = s_fading,
        .leaving = yk_app_leaving() || yk_app_power_sleeping(),
    };
    in.usb_known = yk_app_power_usb(&in.usb);
    taskENTER_CRITICAL(&s_mux);
    in.off_asked = s_off_asked, in.on_asked = s_on_asked;
    s_off_asked = s_on_asked = false;
    in.key_down = s_keys.pressed;
    // The app put the panel to sleep or woke it with its own hands (an own_screen app), outside our fade: what it did
    // it knows, so it is not told, but the next of ours is, whatever this tick does (BOSS-2 12-09 ③⑥).
    const bool others = !s_fading && s_idle.lit == in.panel_asleep;
    const yk_idle_out_t o = yk_idle_tick(&s_idle, &in);
    s_dark_keys = !s_idle.lit && !in.own_screen;
    taskEXIT_CRITICAL(&s_mux);
    if (others) s_told_lit = !in.panel_asleep;
    switch (o.act) {
    case YK_IDLE_OFF: screen_off(&o); break;
    case YK_IDLE_ON: screen_on(&o); break;
    case YK_IDLE_HOME: go_home(o.idle_s); break;
    case YK_IDLE_NONE: break;
    }
}

void yk_app_idle_ready(void) {
    if (s_running || !yk_app_is_extension() || board_brightness_raw_get() < 0) return;  // no display: nothing to darken
    taskENTER_CRITICAL(&s_mux);
    yk_idle_init(&s_idle, now_ms());
    yk_dark_keys_init(&s_keys);
    taskEXIT_CRITICAL(&s_mux);
    if (board_lock(2000) != ESP_OK) {
        ESP_LOGE(TAG, "board lock not had: the framework does not darken the screen");
        return;
    }
    lv_timer_create(tick, YK_IDLE_TICK_MS, NULL);
    board_unlock();
    s_running = true;
    printf("YAY_APP idle start own_screen=%d rules=%d screen_off_s=%d\n", yk_app_own_screen(), yk_app_idle_rules(),
           yk_app_screen_off_s());
}

int yk_app_idle_dev(int argc, char **argv) {
    const char *sub = argc > 1 ? argv[1] : "";
    if (!strcmp(sub, "off")) yk_app_screen_off();
    else if (!strcmp(sub, "on")) yk_app_screen_on();
    else if (!strcmp(sub, "home")) {
        // The bench's: back to Yay idle now, as if nobody had used it for `s` (default 1800) seconds.
        const int s = argc > 2 ? atoi(argv[2]) : YK_APP_IDLE_HOME_S;
        taskENTER_CRITICAL(&s_mux);
        const bool already = s_idle.home;
        s_idle.home = true;
        taskEXIT_CRITICAL(&s_mux);
        if (!already) go_home(s);
        return 0;
    } else if (sub[0]) {
        printf("yay idle [off|on|home [s]]\n");
        return 1;
    }
    bool usb = false;
    const bool usb_known = yk_app_power_usb(&usb);
    taskENTER_CRITICAL(&s_mux);
    const yk_idle_t s = s_idle;
    taskEXIT_CRITICAL(&s_mux);
    const int64_t now = now_ms();
    printf("YAY_APP idle running=%d lit=%d input_ago_ms=%lld screen_off_s=%d own_screen=%d rules=%d usb=%d keep_on=%d "
           "keep_awake=%d asleep=%d home=%d\n",
           s_running, s.lit, (long long)(now - s.input_ms), yk_app_screen_off_s(), yk_app_own_screen(),
           yk_app_idle_rules(), usb_known ? (int)usb : -1, yk_app_keep_on_now(), s_keep_awake, board_display_asleep(),
           s.home);
    return 0;
}
