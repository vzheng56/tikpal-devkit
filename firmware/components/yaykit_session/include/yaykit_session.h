// The main firmware's one connection to the cloud (docs/design/yay-device.md 4.1, 6.7): a WebSocket over TLS
// that carries JSON text frames and one Opus packet per binary frame. It only connects, sends, receives and
// reconnects (1, 2, 4, 8, 15, 30 s, each ±25 %, back to 1 s only after a hello.ok); what the messages mean is the
// state machine's business.
//
// Development builds can talk to tools/yay_dev.py's bridge over the USB console instead ("usb" as the URL), so
// the whole conversation runs against yaykit/scripts/mock-voice-server.ts before the device has Wi-Fi.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "yk_proto.h"
#include "yk_conn_drop.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Global's voice session, the region table's row 0 (yaykit_cloud's yk_regions_gen.h; yaykit/tests/deployments.test.ts
 *  holds the two equal). Kept for code built against it; from now on use yk_session_url(), which is this device's. */
#define YK_SESSION_URL "wss://device.yaykit.io/device/v1/session"
#define YK_SESSION_USB "usb"

/** The production voice session this device uses (yk_session_url.c): YK_SESSION_URL with CONFIG_YK_REGIONS off; on,
 *  this device's region's (yaykit_cloud's yk_region.h), global's still YK_SESSION_URL; a development build's test
 *  deployment for the row (yaykit_cloud's yk_region_test.h, Yay's `region set`) is wss:// on its device host. A session
 *  against anything else is a development server. Never NULL. */
const char *yk_session_url(void);

typedef enum {
    YK_SESSION_IDLE,        // not started, or waiting for the network
    YK_SESSION_CONNECTING,
    YK_SESSION_UP,          // hello sent
    YK_SESSION_DOWN,        // lost; retrying after a back-off
} yk_session_state_t;

typedef struct {
    const char *url;       // YK_SESSION_URL, a development server, or YK_SESSION_USB
    const char *firmware;  // "yay/0.1.0" (X-Yaykit-Firmware)
    /** The bearer token (yaykit_cloud's yk_account_token()); NULL sends none. Called before every connection
     *  (fresh false: a cached token still good for a minute will do) and after session.reauth (fresh true: the
     *  server wants a new one, so call yk_account_token_expired() first; answered with `auth`), in the session's
     *  task, which has 8 KB of internal stack. */
    esp_err_t (*token)(char *out, size_t size, bool fresh);
    /** The hello for this connection (yk_proto_hello()); the session frees it. */
    char *(*hello)(void *ctx);
    /** These three run in the session's task (or the WebSocket client's): keep them short. session.reauth is
     *  handled here and never reaches on_message. */
    void (*on_state)(yk_session_state_t state, void *ctx);
    void (*on_message)(const yk_srv_msg_t *msg, void *ctx);
    void (*on_audio)(int line, int seq, const uint8_t *packet, size_t bytes, void *ctx);
    void *ctx;
    /** Started held closed, as if yk_session_hold(true) came at once: nothing connects (no token, no WebSocket) until
     *  yk_session_hold(false). yk_session_hold() itself does nothing before the start. Not on the USB bridge. */
    bool held;
} yk_session_config_t;

esp_err_t yk_session_start(const yk_session_config_t *cfg);
yk_session_state_t yk_session_state(void);
const char *yk_session_state_name(yk_session_state_t state);

/** Sends a JSON text frame and frees it (NULL is ignored). ESP_ERR_INVALID_STATE when not up. */
esp_err_t yk_session_send(char *json);
/** One microphone packet; the frame sequence number counts by itself (yk_session_new_turn() restarts it). */
esp_err_t yk_session_send_audio(const uint8_t *packet, size_t bytes);
void yk_session_new_turn(void);

/** Try again now (the network came back). */
void yk_session_kick(void);
/** The TLS session kept across restarts goes (a factory reset: it says who this device was). */
void yk_session_forget_ticket(void);
/** Close and reconnect (a new token after session.reauth is sent with `auth` instead; this is for 4001). */
void yk_session_reconnect(void);
/** Quick PONG (Yay 0.3.3, 统管 12-02; yk_conn_pong.h): on, the connection's PING goes every 5 s instead of 20, and
 *  10 s with no PONG drops it at once (`YAY_NET drop cause=pong_quick`) to reconnect as after any drop, rather than
 *  after the client's own 45 s; off, 20 s and 45 s as ever. Judged by PONGs, never by data frames. Yay turns it on for
 *  思考中 and 回话中 (YAY_THINKING, YAY_REPLYING) only. Kept until changed: the session's task applies it to the
 *  connection up and to each next one, and the 10 s start over at each change and at each connection (asked again as
 *  it is: no change, the 10 s go on). Any task; before the start it is only kept.
 *  Nothing on the USB bridge. */
void yk_session_quick_pong(bool on);
/** The session's last drop was quick PONG's (no PONG in 10 s while on): for on_state's YK_SESSION_DOWN, which the
 *  session's task calls right after it. False again from the next connection tried. */
bool yk_session_quick_pong_dropped(void);
/** The production session follows the device's region (两套部署: an activation stored another one, so yk_session_url()
 *  is another address now): from the next connection on it goes to yk_session_url(), without a restart; a connection
 *  up or being made now is dropped and the back-off cut short. ESP_OK and nothing done when it is there already. It
 *  takes no address: only ever the device's own production session, never one from a message or an app. Call it only
 *  for a session started on the production session (Yay checks it is not a development server's): a wss:// one; the USB
 *  bridge, a ws:// one or no session at all is ESP_ERR_INVALID_STATE, nothing changed. The TLS ticket kept is the old
 *  host's: none is offered to the new one. */
esp_err_t yk_session_follow_region(void);
/** Closes the connection as WebSocket closes it, then holds the session closed (as yk_session_hold(true)): a close
 *  frame (1000) after every frame sent before it, then the server's close waited for, `timeout_ms` in all. For leaving
 *  before a restart: the restart drops the connection without a word, and what TLS had not got out yet is lost with
 *  it (Language Buddy's practice.end, 10-25). The server closes back only once it has read everything before it (one
 *  stream, in order), so ESP_OK says the last messages got there. ESP_ERR_TIMEOUT: sent, nothing back in time;
 *  ESP_ERR_INVALID_STATE: no connection up, or it went before the server's close; ESP_FAIL: the frame could not be
 *  sent; ESP_ERR_NOT_SUPPORTED: the USB bridge. Nothing is sent after it; yk_session_hold(false) connects again.
 *  Not from the session's own callbacks. */
esp_err_t yk_session_close(uint32_t timeout_ms);
/** Hold the session closed (true) and let it reconnect (false): the phone link and an install need the memory TLS
 *  takes (docs/design/yay-device.md 6.3: pairing, installing and talking exclude each other). The USB bridge is never
 *  held (no TLS there, and the bridge connects only once). Held while a connection is being made: a token being fetched
 *  goes on to its end, then it stops there with no WebSocket; a WebSocket already dialling is torn down, up to its network
 *  timeout. yk_session_state() says when it is closed. */
bool yk_session_hold(bool hold);  // false when it does not apply (the USB bridge, not started)
/** Held closed on purpose (yk_session_hold(true)): a session that is not up then is not a network fault. */
bool yk_session_held(void);
/** The WebSocket client's task: the least of its stack never used (bytes, FreeRTOS's high-water mark) as seen after each
 *  text message it handed on, since start; 0 before the first (Yay 0.3: its stack is small, the messages grew). The
 *  development USB bridge's messages are its console's. Any task. */
uint32_t yk_session_ws_stack_left(void);

typedef struct {
    uint32_t connects, drops;
    uint32_t sent_text, sent_audio, recv_text, recv_audio, invalid;
    uint32_t connect_ms;  // last connection: start to hello sent
} yk_session_stats_t;
void yk_session_stats(yk_session_stats_t *out);

/** How the session went away and came back (Yay 0.1.20 4.8; the report's `net`, yk_conn_drop.h): a copy, any task.
 *  Drops are the session going down by itself after it was up; held or closed on purpose is none. */
void yk_session_drop(yk_drop_t *out);
/** A report carrying `n` drops went out: those are said (the latest stays known). */
void yk_session_drop_taken(uint32_t n);

/** Development builds only (CONFIG_YAY_DEV; Yay's `yay consent`): as if the platform said the account's voice consent now
 *  (两套部署 · 语音同意): 1 allowed, 0 refused (as consent.voice), -1 untold (as a hello.ok without voiceConsent). Kept as
 *  those are (yaykit_cloud's yk_voice_consent.h), NVS written here: an internal-RAM stack (the console's). Nothing is sent,
 *  on_message hears nothing: the caller tells its own loop. Not built in a release. */
void yk_session_dev_voice(int8_t said);


/** `session stat` and, in development builds, `ys <c|d|t|b> [base64]` for the USB bridge. */
esp_err_t yk_session_register_console(void);

#ifdef __cplusplus
}
#endif
