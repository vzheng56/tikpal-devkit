// yk_app_idle_logic.h: an extension's screen and its way back to Yay, pure.
#include "yk_app_idle_logic.h"

#include "yk_key_types.h"

void yk_idle_init(yk_idle_t *s, int64_t now_ms) {
    *s = (yk_idle_t){.lit = true, .input_ms = now_ms, .dark_ms = -1};
}

void yk_idle_home_failed(yk_idle_t *s, int64_t now_ms) {
    static const int64_t backoff[] = YK_IDLE_HOME_RETRY_MS;
    const int n = (int)(sizeof(backoff) / sizeof(backoff[0]));
    s->home = false;
    s->home_after_ms = now_ms + backoff[s->home_fails < n ? s->home_fails : n - 1];
    s->home_fails++;
}

int yk_idle_lit_level(int before, int shared, bool low, int cap) {
    const int level = before > 0 ? before : shared;
    return low && level > cap ? cap : level;
}

void yk_idle_input(yk_idle_t *s, int64_t now_ms) {
    if (now_ms > s->input_ms) s->input_ms = now_ms;
}

void yk_idle_wake(yk_idle_t *s, int64_t now_ms) {
    yk_idle_input(s, now_ms);
    s->wake = true;
}

static yk_idle_out_t say(yk_idle_t *s, yk_idle_do_t act, const char *why, int64_t now_ms, int64_t idle_ms) {
    if (act == YK_IDLE_OFF) s->lit = false, s->dark_ms = now_ms;
    if (act == YK_IDLE_ON) s->lit = true, s->dark_ms = -1, s->input_ms = now_ms;
    if (act == YK_IDLE_HOME) s->home = true;
    const int64_t idle_s = idle_ms / 1000;
    return (yk_idle_out_t){.act = act, .why = why, .idle_s = idle_s > 2147483647 ? 2147483647 : (int)idle_s, .idle_ms = idle_ms};
}

yk_idle_out_t yk_idle_tick(yk_idle_t *s, const yk_idle_in_t *in) {
    const int64_t now = in->now_ms;
    const bool wake = s->wake;
    s->wake = false;
    if (in->leaving || s->home) return (yk_idle_out_t){.act = YK_IDLE_NONE, .why = ""};
    // The cable pulled is a use: whoever pulls it is about to (Yay's doze, 90f309688).
    if (in->usb_known) {
        if (s->usb_known && s->usb && !in->usb) yk_idle_input(s, now);
        s->usb_known = true, s->usb = in->usb;
    }
    if (in->key_down) yk_idle_input(s, now);  // a press going on (a long hold, talking) is a use all along
    // Kept on (a breath, a round's results): a use all along, so the screen-off time and home's 30 minutes count from
    // its end. At work in the dark (keep_awake): no use, but home's 30 minutes count from its end (BOSS-2 12-09).
    if (in->keep_on) yk_idle_input(s, now);
    if (s->awake && !in->keep_awake) s->awake_end_ms = now;
    s->awake = in->keep_awake;
    // Sound: one stretch while the gaps stay under YK_IDLE_AUDIO_GAP_MS (the 100 ms ticks never split it); ended, it
    // puts home off from its last sound if it lasted YK_IDLE_AUDIO_MIN_MS or more.
    if (in->playing) {
        if (!s->play) s->play = true, s->play_since_ms = now;
        s->play_last_ms = now;
    } else if (s->play && now - s->play_last_ms >= YK_IDLE_AUDIO_GAP_MS) {
        if (s->play_last_ms - s->play_since_ms >= YK_IDLE_AUDIO_MIN_MS) s->audio_end_ms = s->play_last_ms;
        s->play = false;
    }
    // The panel as it is, outside our own fade: put to sleep by someone else's hand (an app's own
    // board_display_sleep()), dark; woken so (its board_display_wake()), lit and a use.
    if (!in->fading) {
        if (s->lit && in->panel_asleep) s->lit = false, s->dark_ms = now;
        else if (!s->lit && !in->panel_asleep) s->lit = true, s->dark_ms = -1, yk_idle_input(s, now);
    }
    const int64_t touched = now - (in->touch_idle_ms > 0 ? in->touch_idle_ms : 0);
    const int64_t last = s->input_ms > touched ? s->input_ms : touched;
    const int64_t idle = now - last;
    if (!s->lit) {
        if (in->on_asked) return say(s, YK_IDLE_ON, "app", now, idle);
        if (wake) return say(s, YK_IDLE_ON, "key", now, idle);
        if (in->system_up) return say(s, YK_IDLE_ON, "system", now, idle);
        // A touch while it fades out (the panel still reads them; asleep it does not): lit again.
        if (in->fading && touched > s->dark_ms) return say(s, YK_IDLE_ON, "touch", now, idle);
    } else {
        if (in->on_asked) yk_idle_input(s, now);
        if (in->system_up) {
            yk_idle_input(s, now);  // the ring and the rest keep it lit while up; the rest counts from when they go
            return say(s, YK_IDLE_NONE, "", now, 0);
        }
        if (in->off_asked && !in->on_asked) return say(s, YK_IDLE_OFF, "app", now, idle);
        if (!in->own_screen && in->screen_off_s > 0 && idle >= (int64_t)in->screen_off_s * 1000)
            return say(s, YK_IDLE_OFF, "rest", now, idle);
    }
    // Back to Yay: the rules on, on the battery, nothing kept on or at work, the screen dark (or the app's own), and
    // nobody for YK_APP_IDLE_HOME_S. Yay starts dark and its doze counts the time from this idle.
    // Sounding now: not home (within the cap), whatever the stretch; a stretch past YK_IDLE_AUDIO_MIN_MS, going on or
    // over, puts home's 30 minutes after it, but home YK_IDLE_AUDIO_MAX_MS after the last real use at the latest.
    const bool capped = now - last >= YK_IDLE_AUDIO_MAX_MS;
    const bool sounding = in->playing && !capped;
    const bool long_now = s->play && s->play_last_ms - s->play_since_ms >= YK_IDLE_AUDIO_MIN_MS;
    int64_t from = s->awake_end_ms > last ? s->awake_end_ms : last;
    int64_t audio_ref = long_now ? now : s->audio_end_ms;
    const int64_t audio_cap = last + YK_IDLE_AUDIO_MAX_MS - (int64_t)YK_APP_IDLE_HOME_S * 1000;
    if (audio_ref > audio_cap) audio_ref = audio_cap;
    if (audio_ref > from) from = audio_ref;
    if (in->rules && in->usb_known && !in->usb && !in->keep_on && !in->keep_awake && !sounding && !in->system_up &&
        (in->own_screen || !s->lit) && now >= s->home_after_ms && now - from >= (int64_t)YK_APP_IDLE_HOME_S * 1000)
        return say(s, YK_IDLE_HOME, "idle", now, idle);  // idleS: since the last real use, not since `from`
    return say(s, YK_IDLE_NONE, "", now, idle);
}

void yk_dark_keys_init(yk_dark_keys_t *k) { *k = (yk_dark_keys_t){0}; }

void yk_dark_keys_reset(yk_dark_keys_t *k) { k->pressed = k->held = k->eat_tap = false; }

yk_dark_do_t yk_dark_key(yk_dark_keys_t *k, bool dark, int type, int64_t at_ms) {
    if (type == YK_KEY_DOWN) k->pressed = true;
    if (type == YK_KEY_UP) k->pressed = false;
    if (k->held) {
        if (type == YK_KEY_HOLD) {
            k->held = false;
            return YK_DARK_HELD_WAKE;
        }
        if (type == YK_KEY_UP) {
            k->held = false;
            k->eat_tap = true;  // its TAP comes now, or later (delay_tap), or never (a DOUBLE instead)
            return YK_DARK_EAT_WAKE;
        }
        return YK_DARK_EAT;
    }
    if (k->eat_tap) {
        // The press that lit it: its TAP is nobody's when it comes, even after the next press's DOWN (delay_tap:
        // DOWN1 UP1 DOWN2 TAP1 HOLD2). A DOUBLE or a HOLD means it never will; a DOWN or an UP goes on as ever.
        if (type == YK_KEY_TAP) {
            k->eat_tap = false;
            return YK_DARK_EAT;
        }
        if (type == YK_KEY_DOUBLE || type == YK_KEY_HOLD) k->eat_tap = false;
    }
    if (dark && type == YK_KEY_DOWN) {
        k->held = true;
        k->eat_tap = false;  // dark again before the last lighting press's TAP came: this press is the one now (BOSS-2 ④)
        k->down_ms = at_ms;
        return YK_DARK_EAT;
    }
    return YK_DARK_PASS;  // a press that began lit is the app's to the end, dark or not
}

const char *yk_idle_do_name(yk_idle_do_t d) {
    static const char *const names[] = {"none", "off", "on", "home"};
    return (unsigned)d < sizeof(names) / sizeof(names[0]) ? names[d] : "?";
}
