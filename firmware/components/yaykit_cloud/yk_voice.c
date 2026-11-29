// What the device was told of its account's voice consent (yk_voice_consent.h): RAM, and yk_acct `vc` (u8: 1 allowed,
// 2 denied; no key: untold). Told by hello.ok and consent.voice (yaykit_session) and by every token's answer
// (yaykit_account); asked again by a fresh token when DENIED stands in the way of a call (yk_voice_consent_held).
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "nvs.h"
#include "yaykit_account.h"
#include "yk_voice_consent.h"
#include "yk_voice_store.h"

static volatile uint8_t s_state;  // yk_voice_consent_t
static volatile bool s_dirty;
static bool s_asked;              // yk_voice_consent_held() asked once at least ...
static int64_t s_asked_us;        // ... last at this esp_timer time

yk_voice_consent_t yk_voice_consent(void) { return (yk_voice_consent_t)s_state; }

bool yk_voice_consent_denied(void) { return s_state == YK_VOICE_CONSENT_DENIED; }

bool yk_voice_consent_set(int8_t said) {
    const uint8_t next = said < 0 ? YK_VOICE_CONSENT_UNTOLD : said ? YK_VOICE_CONSENT_ALLOWED : YK_VOICE_CONSENT_DENIED;
    if (next == s_state) return false;
    printf("YK_VOICE consent from=%u to=%u\n", (unsigned)s_state, (unsigned)next);
    s_state = next;
    s_dirty = true;
    return true;
}

void yk_voice_consent_save(void) {
    if (!s_dirty) return;
    s_dirty = false;
    nvs_handle_t h;
    if (nvs_open("yk_acct", NVS_READWRITE, &h) != ESP_OK) return;
    const uint8_t v = s_state;
    if (v) nvs_set_u8(h, "vc", v);
    else nvs_erase_key(h, "vc");
    nvs_commit(h);
    nvs_close(h);
}

void yk_voice_consent_forget(void) {
    yk_voice_consent_set(-1);
    yk_voice_consent_save();
}

void yk_voice_consent_load(void) {
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("yk_acct", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "vc", &v) != ESP_OK || v > YK_VOICE_CONSENT_DENIED) v = 0;
        nvs_close(h);
    }
    s_state = v;
}

void yk_voice_consent_token(const cJSON *answer) {
    const cJSON *said = cJSON_GetObjectItemCaseSensitive(answer, "voiceConsent");
    if (cJSON_IsBool(said) && yk_voice_consent_set(cJSON_IsTrue(said))) yk_voice_consent_save();
}

bool yk_voice_consent_recheck_due(void) {
    return s_state == YK_VOICE_CONSENT_DENIED &&
           (!s_asked || esp_timer_get_time() - s_asked_us >= (int64_t)YK_VOICE_RECHECK_MS * 1000);
}

bool yk_voice_consent_held(void) {
    if (s_state != YK_VOICE_CONSENT_DENIED) return false;
    if (!yk_voice_consent_recheck_due()) return true;
    s_asked = true;
    s_asked_us = esp_timer_get_time();  // failed or not: never sooner again
    yk_account_token_expired();          // the cached one said nothing new: a fresh one, its answer read
    char token[512];
    const char *code = NULL;
    const esp_err_t err = yk_account_token(token, sizeof(token), &code);
    memset(token, 0, sizeof(token));
    printf("YK_VOICE recheck %s consent=%u\n", err == ESP_OK ? "ok" : code ? code : "?", (unsigned)s_state);
    return s_state == YK_VOICE_CONSENT_DENIED;
}
