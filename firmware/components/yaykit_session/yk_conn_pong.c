// Quick PONG while Yay replies (yk_conn_pong.h).
#include "yk_conn_pong.h"

void yk_pong_up(yk_pong_t *p, int64_t now_ms) {
    p->up = true;
    p->quick = false;
    p->since_ms = now_ms;
}

void yk_pong_down(yk_pong_t *p) {
    p->up = false;
    p->quick = false;
}

bool yk_pong_set(yk_pong_t *p, bool quick, int64_t now_ms) {
    if (!p->up || p->quick == quick) return false;
    p->quick = quick;
    p->since_ms = now_ms;
    return true;
}

void yk_pong_got(yk_pong_t *p, int64_t now_ms) {
    if (p->up && now_ms > p->since_ms) p->since_ms = now_ms;
}

int yk_pong_ping_s(const yk_pong_t *p) { return p->quick ? YK_PONG_QUICK_PING_S : YK_PONG_PING_S; }

int32_t yk_pong_timeout_ms(const yk_pong_t *p) { return p->quick ? YK_PONG_QUICK_WAIT_MS : YK_PONG_TIMEOUT_S * 1000; }

bool yk_pong_stalled(const yk_pong_t *p, int64_t now_ms) {
    return p->up && p->quick && now_ms - p->since_ms >= YK_PONG_QUICK_WAIT_MS;
}

int64_t yk_pong_wait_ms(const yk_pong_t *p, int64_t now_ms) {
    if (!p->up || !p->quick) return -1;
    const int64_t left = p->since_ms + YK_PONG_QUICK_WAIT_MS - now_ms;
    return left > 0 ? left : 0;
}
