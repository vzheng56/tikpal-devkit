// Changing what yk_voice_consent() says: yaykit_cloud's own and yaykit_session's (its PRIV_INCLUDE_DIRS), never in include/:
// as yk_region_store.h, no app says it (the kit's review blocks every name here: devkit/review/symbols.json).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"

/** How seldom yk_voice_consent_held() asks the platform again (总策划 11-23): at most once a request, 10 s apart. */
#define YK_VOICE_RECHECK_MS 10000

/** What the platform said: 1 agreed, 0 not, -1 nothing (UNTOLD). RAM only, any task (the WebSocket client's too). True
 *  when it changed: then yk_voice_consent_save() keeps it. */
bool yk_voice_consent_set(int8_t said);
/** Back to UNTOLD (an unbinding, a new owner, another region). RAM, then NVS: an internal-RAM stack. */
void yk_voice_consent_forget(void);
/** NVS `vc` as RAM has it, when it changed since: an internal-RAM stack. */
void yk_voice_consent_save(void);
/** Read `vc` from NVS into RAM (yk_account_init): an internal-RAM stack. */
void yk_voice_consent_load(void);
/** POST /device/v1/token's answer (device-api.ts tokenAnswer): its `voiceConsent` kept and saved when it is a boolean;
 *  left out or anything else, what was kept stays (a token may come from a Yaykit from before: unlike hello.ok, where
 *  none is untold). yaykit_account calls it for every token; NVS: an internal-RAM stack (the token's own). */
void yk_voice_consent_token(const cJSON *answer);
/** DENIED, and YK_VOICE_RECHECK_MS since yk_voice_consent_held() last asked (or it never did): it would ask now. */
bool yk_voice_consent_recheck_due(void);
/** The calls with the user's voice in them ask this when DENIED was kept (an HTTP-only firmware has no session to hear
 *  the account agreed since): a fresh token first (no voice in it; its answer says voiceConsent), when
 *  yk_voice_consent_recheck_due(), then whether it is still DENIED. True: hold the voice back (as the platform would
 *  refuse it); false: it may go (never DENIED, or not any more). Blocking when it asks (two HTTPS requests): a task with
 *  8 KB of internal stack, the caller's own kept connection closed first (two TLS sessions never at once). */
bool yk_voice_consent_held(void);
