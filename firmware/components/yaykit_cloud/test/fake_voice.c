// test_me's yk_voice_consent (yk_voice.c without NVS nor tokens): what the device was told, set by the test (g_voice);
// how many times it was kept; and the platform asked again (yk_voice_consent_held: g_voice_asks, g_voice_due says
// whether it is time to, g_voice_then what the fresh token's answer says).
#include "fake_voice.h"

yk_voice_consent_t g_voice, g_voice_then = YK_VOICE_CONSENT_DENIED;
int g_voice_saves, g_voice_asks;
bool g_voice_due = true;

yk_voice_consent_t yk_voice_consent(void) { return g_voice; }
bool yk_voice_consent_denied(void) { return g_voice == YK_VOICE_CONSENT_DENIED; }
bool yk_voice_consent_set(int8_t said) {
    const yk_voice_consent_t next = said < 0 ? YK_VOICE_CONSENT_UNTOLD : said ? YK_VOICE_CONSENT_ALLOWED : YK_VOICE_CONSENT_DENIED;
    if (next == g_voice) return false;
    g_voice = next;
    return true;
}
void yk_voice_consent_save(void) { g_voice_saves++; }
void yk_voice_consent_forget(void) { g_voice = YK_VOICE_CONSENT_UNTOLD; }
void yk_voice_consent_load(void) {}
void yk_voice_consent_token(const cJSON *answer) { (void)answer; }
bool yk_voice_consent_recheck_due(void) { return g_voice == YK_VOICE_CONSENT_DENIED && g_voice_due; }
bool yk_voice_consent_held(void) {
    if (g_voice != YK_VOICE_CONSENT_DENIED) return false;
    if (g_voice_due) {
        g_voice_asks++;
        g_voice = g_voice_then;
    }
    return g_voice == YK_VOICE_CONSENT_DENIED;
}
