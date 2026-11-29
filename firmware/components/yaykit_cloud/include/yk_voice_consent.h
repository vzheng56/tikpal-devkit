// 两套部署 · 语音同意，设备从源头不发（hello.ok voiceConsent、consent.voice）: what this device was last told of its
// account's voice consent, kept in yk_acct `vc` beside the binding and the region, so that every firmware on the device
// reads the same. Only yaykit_session (hello.ok, consent.voice) and yaykit_cloud itself (the token's answer) change it;
// an app only reads it.
//
// Three states:
//   UNTOLD   nothing said: overseas (it never says), a server from before, a hello.ok without the field, after an
//            unbinding, a new owner or another region. Everything goes as before it, and the platform refuses.
//   ALLOWED  the account agreed to voice.
//   DENIED   the account has not agreed, or withdrew: not one byte of the user's voice leaves the device, listen.start
//            included. The components refuse by themselves exactly as the platform would (OPERATION_NOT_ALLOWED with
//            consent "voice", yk_srv_msg_t.consent / yk_cloud_*_consent()), so the screens of V2-V5 come as they are.
//            What is recorded on the device stays there and goes once it is ALLOWED or UNTOLD again.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    YK_VOICE_CONSENT_UNTOLD = 0,
    YK_VOICE_CONSENT_ALLOWED = 1,
    YK_VOICE_CONSENT_DENIED = 2,
} yk_voice_consent_t;

/** As last told (RAM, any task, never blocks): read from NVS once by yk_account_init(). */
yk_voice_consent_t yk_voice_consent(void);
/** yk_voice_consent() == YK_VOICE_CONSENT_DENIED: the one state that holds the user's voice back. */
bool yk_voice_consent_denied(void);

#ifdef __cplusplus
}
#endif
