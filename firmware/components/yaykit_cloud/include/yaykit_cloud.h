// Device API client for first-party firmware (services/device). HTTPS with the certificate bundle; every call
// turns Bluetooth off first and waits for Wi-Fi. Error codes are stable strings for the UI:
//   NO_WIFI, LINK (Bluetooth came on while it waited for Wi-Fi: nothing sent), NETWORK, DEVICE_NOT_ACTIVATED,
//   CREDITS_EXHAUSTED, RATE_LIMITED, VOICE_BUSY, SERVICE_BUSY,
//   CONTENT_BLOCKED, OPERATION_NOT_ALLOWED, AUDIO, SERVER.
// Level 2 (YK_CLOUD_API_LEVEL, the device API v1 of docs/design/yay-device.md §13.4) adds a function per capability and
// gives their refusals as the API names them (yk_api_code: FILE_GONE, VERSION_CONFLICT…). Check a capability with
// yk_cloud_has() after yk_cloud_me() before calling it, and read limits with yk_cloud_limit() instead of fixing them.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "esp_err.h"
#include "yk_cloud_types.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"  // host tests say theirs with -D
#endif

/** One server-sent event of a streaming call: "heard", "answer", "done" or "error", with its parsed JSON. */
typedef void (*yk_cloud_event_fn)(const char *event, const cJSON *data, void *ctx);

/** The device API this device uses, e.g. https://device.yaykit.io: every request's (yk_region.c). CONFIG_YK_CLOUD_ORIGIN
 *  with CONFIG_YK_REGIONS off; on, this device's region's (yk_region.h), global's still CONFIG_YK_CLOUD_ORIGIN. A
 *  development build with them on may have a test deployment stand in for a row (yaykit_cloud's yk_region_test.h,
 *  Yay's `region set`): then that row's is its origin. */
const char *yk_cloud_origin(void);


/** GET /device/v1/me: credits and owner. The owner's nickname and locale are kept (yaykit_account), as at activation. */
esp_err_t yk_cloud_me(yk_cloud_me_t *out, const char **code);
/** yk_cloud_me(), but with `keep_owner` false the kept owner (nickname, locale) is left as it is: for Yay, whose language
 *  comes only with hello.ok (it changes the screen and the lists with it), reading /me for its time zone. */
esp_err_t yk_cloud_me_ex(yk_cloud_me_t *out, bool keep_owner, const char **code);

/** POST /device/v1/hanzi/lookup with a 16-bit mono WAV (at most the manifest's maxSeconds). Calls `on_event` for
 *  each event as it arrives; ESP_OK means the stream completed (an "error" event may still have reported a failure).
 *  Sends on the connection yk_cloud_hanzi_warm() kept, when there is one (and again on a new one if that turns out
 *  closed before the recording was out); prints YK_CLOUD hanzi conn=reused|new … */
esp_err_t yk_cloud_hanzi_lookup(const uint8_t *wav, size_t len, yk_cloud_event_fn on_event, void *ctx,
                                const char **code);
/** 问字 sooner (docs/delivery/2026-10-24-homework-buddy-step1.md 5.5): while the child still speaks, the token, TCP
 *  and TLS of the lookup's connection, with a GET /device/v1/me (it fills *out as yk_cloud_me() does) on a client
 *  kept for the next yk_cloud_hanzi_lookup() of the same task, unless the server asks to close it. One at a time;
 *  kept 30 s at most. */
esp_err_t yk_cloud_hanzi_warm(yk_cloud_me_t *out, const char **code);
/** Closes the kept connection, sending nothing (a recording that is not sent). Nothing when there is none. */
void yk_cloud_hanzi_cool(void);
/** The text lookup (hanzi.v3): the same endpoint with {"text": text} as JSON (the service trims it and keeps 40
 *  characters), no recognition, the same events; for words someone already said (Homework Buddy opened by Yay with
 *  the child's question). */
esp_err_t yk_cloud_hanzi_text(const char *text, yk_cloud_event_fn on_event, void *ctx, const char **code);
/** 两套部署 · 语音单独同意 V5: what the last yk_cloud_hanzi_lookup() or yk_cloud_hanzi_text() refusal said it was held for
 *  want of (yk_api_error_consent on the answer's body, before any event): YK_CLOUD_CONSENT_VOICE when it was 403
 *  OPERATION_NOT_ALLOWED with consent "voice" (the account has not agreed to voice there; the device service asks
 *  only for a recording, never a typed question: consent.ts VOICE_CONSENT_GATES.device), NONE for anything else: a
 *  success, no answer, another refusal, one without it. Each call's *code is as before (nothing tried again for it);
 *  this only adds why. From the task that makes the calls, right after one. */
yk_cloud_consent_t yk_cloud_hanzi_consent(void);

// ---- Level 2: the device API v1 ----

/** Whether this app was granted `capability` ("asr", "files"…), as the last yk_cloud_me() saw it. */
bool yk_cloud_has(const char *capability);
/** A number among a capability's limits ("asr", "maxSeconds"), or `fallback` (also before yk_cloud_me()). */
int yk_cloud_limit(const char *capability, const char *key, int fallback);
/** Whether a capability's list ("asr", "languages") holds `value`. */
bool yk_cloud_allows(const char *capability, const char *list, const char *value);
/** This app's setting `key` as text (strings as they are, other values as JSON), from the last yk_cloud_me(). */
bool yk_cloud_setting(const char *key, char *out, size_t size);

/** POST /device/v1/asr: WAV or Ogg Opus within the app's asr limits; `language` NULL for the app's first. */
esp_err_t yk_cloud_asr(const uint8_t *audio, size_t len, yk_cloud_format_t format, const char *language,
                       yk_cloud_asr_t *out, const char **code);
/** Recognition sooner (开发包 1.16): at the press, while the user still speaks, the token, TCP and TLS of the next
 *  yk_cloud_asr()'s connection (~3 s, by the network), with a GET /device/v1/me (it fills *out as yk_cloud_me() does).
 *  It waits that long: call it from the task that recognizes, or another, never the key's callback or the UI's thread;
 *  start the recording first, do not wait for it. yk_cloud_asr() then sends on it (prints YK_HTTP up conn=reused), and
 *  on a new one when it is older than 30 s, Bluetooth is on, or it closed meanwhile; it is closed after the answer, as
 *  before. No timer closes it: until yk_cloud_asr_cool(), the next yk_cloud_asr() or the next warm it holds ~7.2 KB of
 *  internal RAM (12-03), so a recording not sent is always cooled. Only with TLS's buffers in PSRAM
 *  (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y, the app guide's: else the /me is all it does). One at a time; call it and
 *  yk_cloud_asr() never at once (they may come from different tasks). An app that never calls it is as before. */
esp_err_t yk_cloud_asr_warm(yk_cloud_me_t *out, const char **code);
/** Closes the connection yk_cloud_asr_warm() made, sending nothing (a recording too short, silent, or let go of). Also
 *  before starting Bluetooth while one may be kept. Nothing when there is none: while a warm has not returned yet there
 *  is none to close, so a recording let go of during it is cooled again once the warm returns. */
void yk_cloud_asr_cool(void);
/** 两套部署 · 语音单独同意 (开发包 1.13): why the last yk_cloud_asr() was refused, read from the answer's body
 *  (yk_api_error_consent). YK_CLOUD_CONSENT_VOICE only when it was HTTP 403 {"error":"OPERATION_NOT_ALLOWED",
 *  "consent":"voice"}: on a side that asks voice consent (mainland China, consent.ts VOICE_CONSENT_GATES.device) the
 *  account has not agreed to voice yet. Show YK_NOTICE_VOICE_CONSENT (yk_notice.h) then; do not retry by yourself, ask
 *  again when the user next speaks. NONE for anything else: a success, no answer, another refusal, OPERATION_NOT_ALLOWED
 *  without it (the app not allowed asr, a frozen account), a value this firmware does not know. Overseas never sends it:
 *  there this is always NONE. *code is as before (OPERATION_NOT_ALLOWED either way) and nothing is sent again for it;
 *  an app that never reads this takes the refusal as "not allowed", as ever. Each yk_cloud_asr() sets it, nothing else
 *  does. From the task that makes the calls, right after one. */
yk_cloud_consent_t yk_cloud_asr_consent(void);
/** POST /device/v1/llm/chat: `on_delta` for each piece of the answer, then `done` (may be NULL). ESP_FAIL with the
 *  error event's code, or NETWORK when the stream stops before its done event. */
esp_err_t yk_cloud_chat(const yk_cloud_chat_t *request, yk_cloud_delta_fn on_delta, void *ctx, yk_cloud_chat_done_t *done,
                        const char **code);
/** POST /device/v1/tts: the text in the app's voice, `on_audio` for each piece as it arrives; `credits` may be NULL.
 *  ESP_FAIL with the error event's code, or NETWORK when the stream stops before its done event (some speech may
 *  have played). Playing it needs yaykit_speak's Opus input (F0, not in this component): until then, ask for
 *  "pcm" (16-bit mono at the sample rate asked). */
esp_err_t yk_cloud_tts(const char *text, const yk_cloud_tts_t *options, yk_cloud_audio_fn on_audio, void *ctx,
                       yk_cloud_charge_t *credits, const char **code);
/** Any scene endpoint (/device/v1/<path>) that answers with events: the body as `content_type`. */
esp_err_t yk_cloud_scene(const char *path, const char *content_type, const uint8_t *body, size_t len,
                         yk_cloud_event_fn on_event, void *ctx, const char **code);

/** POST /device/v1/files: registers (or resumes) a file; `out` holds the next part URLs (yk_cloud_file_free). */
esp_err_t yk_cloud_file_register(const yk_cloud_file_info_t *info, yk_cloud_file_t *out, const char **code);
/** 两套部署 · 语音单独同意 (开发包 1.13): why the last yk_cloud_file_register() was refused, read as yk_cloud_asr_consent()
 *  reads it: YK_CLOUD_CONSENT_VOICE only for HTTP 403 {"error":"OPERATION_NOT_ALLOWED","consent":"voice"} (mainland
 *  China, a recording, kind "recording", while the account has not agreed to voice: consent.ts VOICE_CONSENT_GATES.upload).
 *  Keep the recording on the card and register it again later, not at once; YK_NOTICE_VOICE_CONSENT says why. NONE for
 *  anything else. Overseas never sends it: always NONE there. *code is as before; an app that never reads this takes the
 *  refusal as "not allowed", as ever. Each yk_cloud_file_register() sets it, nothing else does. From the task that makes
 *  the calls, right after one. */
yk_cloud_consent_t yk_cloud_file_register_consent(void);
/** Reads `bytes` bytes of the file from `offset` into `buf` (at most `len`); returns the count, or -1. */
typedef int (*yk_cloud_read_fn)(void *ctx, int64_t offset, uint8_t *buf, size_t len);
/** PUTs one part straight to storage from `read`. UPLOAD_REFUSED: the URL expired or the length was wrong. */
esp_err_t yk_cloud_file_upload(const yk_cloud_part_t *part, yk_cloud_read_fn read, void *ctx, const char **code);
/** POST /device/v1/files/:id/complete. FILE_INCOMPLETE: register again for the missing parts. */
esp_err_t yk_cloud_file_complete(const char *id, yk_cloud_file_t *out, const char **code);
/** 两套部署 · 语音单独同意 (开发包 1.13): why the last yk_cloud_file_complete() was refused, read as yk_cloud_asr_consent()
 *  reads it: YK_CLOUD_CONSENT_VOICE only for HTTP 403 {"error":"OPERATION_NOT_ALLOWED","consent":"voice"} (mainland
 *  China, a recording's completion while the account has not agreed to voice, also when it was withdrawn halfway through
 *  the upload: consent.ts VOICE_CONSENT_GATES.upload; the parts already sent stay). Keep the recording and complete it
 *  later, not at once; YK_NOTICE_VOICE_CONSENT says why. NONE for anything else. Overseas never sends it: always NONE
 *  there. *code is as before; an app that never reads this takes the refusal as "not allowed", as ever. Each
 *  yk_cloud_file_complete() sets it, nothing else does. From the task that makes the calls, right after one. */
yk_cloud_consent_t yk_cloud_file_complete_consent(void);
/** GET /device/v1/files/:id: bytes received, state, transcription. */
esp_err_t yk_cloud_file_status(const char *id, yk_cloud_file_t *out, const char **code);
/** POST /device/v1/files/:id/transcribe, in `language` (NULL: the one asked last). */
esp_err_t yk_cloud_file_transcribe(const char *id, const char *language, yk_cloud_file_t *out, const char **code);
/** 两套部署 · 语音单独同意 (开发包 1.13): why the last yk_cloud_file_transcribe() was refused, read as
 *  yk_cloud_asr_consent() reads it: YK_CLOUD_CONSENT_VOICE only for HTTP 403 {"error":"OPERATION_NOT_ALLOWED",
 *  "consent":"voice"} (mainland China, the account has not agreed to voice yet: show YK_NOTICE_VOICE_CONSENT, keep the
 *  file, ask again later), NONE for anything else. Overseas never sends it: always NONE there. *code is as before; an
 *  app that never reads this takes the refusal as "not allowed", as ever. Each yk_cloud_file_transcribe() sets it,
 *  nothing else does. From the task that makes the calls, right after one. */
yk_cloud_consent_t yk_cloud_file_transcribe_consent(void);
/** DELETE /device/v1/files/:id: the audio and its text go; the device should not send it again. */
esp_err_t yk_cloud_file_delete(const char *id, const char **code);

/** GET /device/v1/data/:collection/:key. DATA_NOT_FOUND when there is none. */
esp_err_t yk_cloud_data_get(const char *collection, const char *key, yk_cloud_data_item_t *out, const char **code);
/** PUT: `version` 0 creates only, n replaces version n, -1 overwrites. VERSION_CONFLICT: *current gets the version. */
esp_err_t yk_cloud_data_put(const char *collection, const char *key, const cJSON *value, int version,
                            yk_cloud_data_item_t *out, int *current, const char **code);
/** DELETE, of `version` only when it is not -1. */
esp_err_t yk_cloud_data_del(const char *collection, const char *key, int version, const char **code);
typedef void (*yk_cloud_data_fn)(const yk_cloud_data_item_t *item, void *ctx);
/** One page of a collection from `cursor` (NULL: the start); `next` gets the next page's cursor ("" at the end). */
esp_err_t yk_cloud_data_list(const char *collection, const char *cursor, yk_cloud_data_fn on_item, void *ctx, char *next,
                             size_t next_size, const char **code);

/** POST /device/v1/deliver: waits for the user's approval in Yay (state pending_approval). TARGET_NOT_CONNECTED: the
 *  user connects the service in Yay first. */
esp_err_t yk_cloud_deliver(const yk_cloud_delivery_info_t *info, yk_cloud_delivery_t *out, const char **code);
/** GET /device/v1/deliveries/:id. */
esp_err_t yk_cloud_delivery_status(const char *id, yk_cloud_delivery_t *out, const char **code);
/** POST /device/v1/deliveries/:id/retry, after it failed, was declined or expired. */
esp_err_t yk_cloud_delivery_retry(const char *id, yk_cloud_delivery_t *out, const char **code);

/** POST /device/v1/records with a JSON array of records; RECORDS_DISABLED until the user agreed. */
esp_err_t yk_cloud_records_push(const cJSON *records, int *accepted, const char **code);
/** GET /device/v1/inbox?since=: `on_item` per item; keep `now` for the next call (`since` NULL the first time). */
esp_err_t yk_cloud_inbox(const char *since, yk_cloud_inbox_fn on_item, void *ctx, char *now, size_t now_size,
                         const char **code);
/** POST /device/v1/status with a report ({firmware:{slug,version}, battery, wifi, storage, slots}). */
esp_err_t yk_cloud_status(const cJSON *report, const char **code);
/** The same with the report as text: nothing of a cJSON tree is alive during the request's TLS. */
esp_err_t yk_cloud_status_text(const char *json, const char **code);
/** R-022 深睡定时醒 (docs/delivery/2026-12-04-r022-deep-sleep-wake.md), Yay only, development builds only for now: POST
 *  /device/v1/wake with `json` (device-api.ts wakeAsk); ESP_OK with the answer's body in `*answer` (free() it), else
 *  NULL and `code` as every call. A token is fetched first when the one kept is about to expire (two TLS more). Only
 *  defined with CONFIG_YAY_DEV or Yay's CONFIG_YAY_DOZE (R-022, in its release since 0.3.5): another firmware's release
 *  links none of it. */
esp_err_t yk_cloud_wake(const char *json, int timeout_ms, char **answer, const char **code);
/** The same asked with the wake pass the last answer gave (device-api.ts wakeAnswer.pass, Yay 0.3.5) as the bearer
 *  instead of the device's token: no token fetched, so a dark wake makes one TLS connection, not three. A pass the
 *  service no longer takes answers 401 with `code` TOKEN_EXPIRED, and the device's own token is left as it was (the
 *  caller gets one and asks again with yk_cloud_wake). The pass never goes in a log. As yk_cloud_wake: with CONFIG_YAY_DEV or CONFIG_YAY_DOZE only. */
esp_err_t yk_cloud_wake_pass(const char *pass, const char *json, int timeout_ms, char **answer, const char **code);

/** Whether the cloud got through lately, for the system pull-down's 「连不上服务器」 (docs/delivery/2026-11-02-system-
 *  pulldown.md 8): every HTTPS connection yaykit_cloud opens (the API, the account's tokens, file parts, downloads)
 *  counts, the last one wins. A failure is a connection that never opened (no answer, DNS, TLS); any answer counts as
 *  through, an error status too. */
typedef enum { YK_CLOUD_REACH_UNKNOWN, YK_CLOUD_REACH_OK, YK_CLOUD_REACH_FAILED } yk_cloud_reach_t;
/** The last connection's outcome, a yk_cloud_reach_t as an int (plain, so that yaykit_app can link it weakly);
 *  UNKNOWN before any since the start. */
int yk_cloud_reach(void);
/** GET /device/v1/apps?layout=&lang= (the main firmware's app ring, P23): the store's stable, signed releases for this
 *  board, as the API's body ({"items":[{slug,name,icon,version,size,sha256,url,signature,minYay,...}]}) in `*json`
 *  (PSRAM; free() it). `layout` NULL: yaykit-v1; `lang` the owner's language (yk_account_locale), asked for as "zh" or
 *  "en" (yk_locale_catalog: "zh…" Chinese, any other English). */
esp_err_t yk_cloud_apps(const char *layout, const char *lang, char **json, const char **code);
/** The same with the newer query (Yay's; an extension asks with yk_cloud_apps() as ever, 固件总策划 12-02): `max` > 0
 *  asks for at most that many apps (`&max=`; Yay 0.3.3 asks for 8, as many as its catalog keeps, 0.3.4 for 30, those
 *  of 「我的应用」), `icon_color` for the icons in colour too (`&iconColor=1`, B-038: the answer's items then carry
 *  iconColorFile, 64 x 64 ARGB8888, beside iconFile; the first 8 from servers before 0.3.4's). Its answer is read up to
 *  48 KB, in PSRAM (30 apps with colour icons: ~37 KB). 0 and false: yk_cloud_apps()'s request to the byte, and its
 *  32 KB. */
esp_err_t yk_cloud_apps_with(const char *layout, const char *lang, int max, bool icon_color, char **json,
                             const char **code);
/** The same, given up when `go_on` (NULL: never) says no (Yay 0.3.10: its list in the background, as
 *  Bluetooth is asked for): asked before connecting, once connected, every 250 ms while the answer is awaited and every 4 KB of it: code
 *  STOPPED, no failure of the network. The TLS handshake itself cannot be stopped. */
esp_err_t yk_cloud_apps_while(const char *layout, const char *lang, int max, bool icon_color, bool (*go_on)(void),
                              char **json, const char **code);
/** GET /device/v1/updates?slug=&version=&layout= (docs/delivery/2026-10-26-yay-update-e.md 2.1): whether a newer
 *  release of `slug` than `version` is there for this device, the body ({"update": null | {version, size, sha256,
 *  url, signature, minYay}}) into *json (PSRAM; free() it). `layout` NULL: yaykit-v1. Slug, version and layout are
 *  sent as they are: letters, digits, '.', '-', '_' only (else BAD_REQUEST). One request against the device API's 20
 *  a minute. */
esp_err_t yk_cloud_updates(const char *slug, const char *version, const char *layout, char **json, const char **code);
/** GET /device/v1/resources?slug=&version=&layout= (Yay 0.1.18 开发文档 4.2, the contract's resourcesAnswer): what the
 *  release running reads outside its image, `{"resources": [{kind, partition, offset, size, sha256, url}]}` (at most 4,
 *  an empty list for a version it does not know), into *json (PSRAM; free() it). Yay asks only when its Pip's place does
 *  not hold its own file. As yk_cloud_updates: safe characters only (else BAD_REQUEST), one request; NOT_FOUND from a
 *  device service from before it. Yay from 0.1.18; extensions have no use for it. */
esp_err_t yk_cloud_resources(const char *slug, const char *version, const char *layout, char **json, const char **code);
/** GET /device/v1/figures (Yay 0.1.18 开发文档 2.4, 4.9; packages/contracts/src/device-api.ts figuresAnswer): the buddies'
 *  picture packs, for Yay to keep on its card, the body ({"figures": [{buddy, theme, size, sha256, url}]}, at most 16)
 *  into *json (PSRAM; free() it). One request, no query; NOT_FOUND from a device service from before it. Yay from 0.1.18;
 *  extensions have no use for it. */
esp_err_t yk_cloud_figures(char **json, const char **code);
/** GET /device/v1/library?lang= (Yay 0.1.19 开发文档 2.2, 4.5; packages/contracts/src/device-api.ts libraryAnswer): the
 *  factory library Yay puts into the shared folders by itself, the body ({"revision", "items": [{id, folder, name, lang,
 *  size, sha256, url}]}, at most 32) into *json (PSRAM; free() it). `lang`: the account's language tag (letters, digits
 *  and '-', at most 15; else BAD_REQUEST). One request; NOT_FOUND from a device service from before it. Yay from 0.1.19;
 *  extensions have no use for it. */
esp_err_t yk_cloud_library(const char *lang, char **json, const char **code);
/** GET /device/v1/prepare?yay=&layout= (docs/delivery/2026-11-06-固件公共能力.md 3.6): what this device should have ready, the
 *  body ({"items": [{slug, version, size, sha256, url, signature}]}, at most 16) into *json (PSRAM; free() it). `yay` the Yay
 *  running; `layout` NULL: yaykit-v1. As yk_cloud_updates: safe characters only (else BAD_REQUEST), one request. */
esp_err_t yk_cloud_prepare(const char *yay, const char *layout, char **json, const char **code);
/** GET a small public file (an app's round-screen icon, /device/v1/apps iconFile.url) from the asset host: https only,
 *  no token, not the device API (not in its 20 requests a minute). At most `size` bytes into `buf`, their count in
 *  *len. Codes: BAD_URL (not https), NO_WIFI, NETWORK, SERVER (not 200), TOO_BIG (more than `size`). The caller checks
 *  what it got (its sha256). */
esp_err_t yk_cloud_get(const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms, const char **code);
/** The same for a file that takes a while (a buddy's picture pack, 628 KB): `go_on` (NULL: never stops) is asked before
 *  connecting and every 4 KB after, and when it says no the connection closes there: code STOPPED, `*len` what came so far.
 *  A read that stalls is only left when `timeout_ms` is up. */
esp_err_t yk_cloud_get_while(const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms,
                             bool (*go_on)(void *ctx), void *ctx, const char **code);
/** The connection yk_cloud_get_on leaves open from one file to the next. All zeros to begin with; the caller's, one task at
 *  a time. */
typedef struct {
    void *client;      // its own; NULL: none open
    int64_t since_ms;  // when it was left idle
    char origin[80];   // "https://host" of it
    int files, opened;  // got so far, and the connections they took (the caller may zero them)
} yk_cloud_line_t;
/** yk_cloud_get for several small files one after another (a buddy's nine pictures, 97 KB: a TLS each took 6 s of every 7,
 *  Yay 0.3.10; only added, YK_API_LEVEL stays): the same host's next one on the connection of the one before. What made a
 *  connection of its own every time still does: another host, the server closing or having closed it, Wi-Fi or Bluetooth
 *  come between, TLS's buffers in internal RAM (no CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC). One that turns out dead: that file
 *  once more, from its start, on a new one, and what comes of that is the answer, as yk_cloud_get's. A file that is not
 *  there (a 4xx, but 408) or is too big is the answer there and then, not asked for again.
 *  Between two files the connection is a TLS session of Yay's: whoever gives up its turn at HTTPS ends the line first.
 *  `go_on` (NULL: never stops) is asked before connecting, as the handshake ends (it cannot be left in between) and every
 *  4 KB; when it says no the connection closes there: code STOPPED, `*len` what came so far. */
esp_err_t yk_cloud_get_on(yk_cloud_line_t *line, const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms,
                          bool (*go_on)(void *ctx), void *ctx, const char **code);
/** Closes it. Nothing when none is open. */
void yk_cloud_line_end(yk_cloud_line_t *line);
/** Where yk_cloud_get_to() hands each piece: `at` is the piece's place in the file. False stops it (code WRITE). */
typedef bool (*yk_cloud_piece_fn)(void *ctx, uint64_t at, const uint8_t *data, size_t len);
/** The same for a file too big for memory (a factory library item, Yay 0.1.19 开发文档 4.5): from byte `from` on (a
 *  Range request when it is not 0), read into `buf` (`size` bytes, 4 KB is plenty) and handed to `piece` as it comes,
 *  `go_on` (NULL: never stops) asked before connecting and before every read. A server that sends the whole file anyway
 *  (200 to a Range) starts at 0: its first piece says `at` 0, and the caller starts its file again. `*got`: the bytes
 *  handed over. https only, no token, not the device API. Codes: BAD_URL, NO_WIFI, NETWORK, SERVER (not 200 or 206, or a
 *  206 from elsewhere than `from`), STOPPED, WRITE. The caller checks what it got (its size and sha256). */
esp_err_t yk_cloud_get_to(const char *url, uint64_t from, uint8_t *buf, size_t size, yk_cloud_piece_fn piece,
                          bool (*go_on)(void *ctx), void *ctx, int timeout_ms, uint64_t *got, const char **code);
