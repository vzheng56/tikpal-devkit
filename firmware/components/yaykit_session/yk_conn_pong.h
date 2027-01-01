// Quick PONG while Yay replies (Yay 0.3.3, 统管 12-02; docs/design/yay-device.md 4.1). 三号机, 12-02 17:54: in 回话中
// the connection stopped bringing anything towards the device (no audio, no reply.end, no PONG either) and only
// the WebSocket client's own 45 s with no PONG dropped it; Yay had given up the reply at 29.5 s and the user waited.
// The device service answers a PING itself, not waiting for the model, so no PONG is a connection stuck on its way to
// the device. While quick is on (yk_session_quick_pong(): Yay's 思考中 and 回话中) the client's PING goes every 5 s, and
// 10 s with no PONG is a stall: the session drops it at once and reconnects as after any drop. Off: 20 s and 45 s, as
// ever, both the client's own.
//
// Judged by PONGs only, never by data frames: a reply that calls a tool (a search, opening an app) may send nothing
// for more than 10 s while its connection is fine. Pure C (test/test_conn.c); the session's task alone keeps it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YK_PONG_PING_S 20            // the WebSocket client's PING, as ever (ws_connect)
#define YK_PONG_TIMEOUT_S 45         // ... and its own PONG timeout (fixed per client: it has no setter)
#define YK_PONG_QUICK_PING_S 5       // quick: a PING every 5 s (esp_websocket_client_set_ping_interval_sec)
#define YK_PONG_QUICK_WAIT_MS 10000  // ... and this long with no PONG is a stall

typedef struct {
    bool up;           // a connection is up: since_ms counts
    bool quick;        // quick on for it (the client's PING set to YK_PONG_QUICK_PING_S)
    int64_t since_ms;  // the last PONG, or the moment the connection came up or quick went on or off, the latest
} yk_pong_t;

/** A connection is up at `now_ms`: counted from now, quick off (its client starts at YK_PONG_PING_S). */
void yk_pong_up(yk_pong_t *p, int64_t now_ms);
/** It went: nothing counted until the next one is up. */
void yk_pong_down(yk_pong_t *p);
/** Quick on or off at `now_ms`, for the connection up (none up: nothing). True when it changed: the client's PING is to
 *  be set to yk_pong_ping_s(). Either way it goes the clock starts over, so that turning it on never finds a PONG of
 *  the 20 s pings already 10 s old. */
bool yk_pong_set(yk_pong_t *p, bool quick, int64_t now_ms);
/** A PONG came at `now_ms`. */
void yk_pong_got(yk_pong_t *p, int64_t now_ms);
/** The client's PING interval now, seconds: YK_PONG_QUICK_PING_S quick, YK_PONG_PING_S otherwise. */
int yk_pong_ping_s(const yk_pong_t *p);
/** How long with no PONG is a stall now, ms: YK_PONG_QUICK_WAIT_MS quick; otherwise YK_PONG_TIMEOUT_S, which the
 *  client itself judges (yk_pong_stalled() never says it). */
int32_t yk_pong_timeout_ms(const yk_pong_t *p);
/** Quick, up, and no PONG in YK_PONG_QUICK_WAIT_MS: drop it now. Off (or nothing up): never. */
bool yk_pong_stalled(const yk_pong_t *p, int64_t now_ms);
/** How long the session's task may wait before looking again, ms (0: now); -1 no end (quick off, or nothing up). */
int64_t yk_pong_wait_ms(const yk_pong_t *p, int64_t now_ms);

#ifdef __cplusplus
}
#endif
