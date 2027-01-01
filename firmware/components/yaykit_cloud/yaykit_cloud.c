#include "yaykit_cloud.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "esp_crt_bundle.h"
#include "lwip/sockets.h"
#include "yaykit_account.h"
#include "yk_api.h"
#include "yk_codec.h"
#include "yk_http.h"
#include "yk_locale.h"
#include "yk_apps_path.h"
#include "yk_sse.h"
#include "yk_voice_consent.h"
#include "yk_voice_store.h"

static const char *TAG = "yk_cloud";
/** This app's capabilities and settings from the last /me (used from the app's own task). */
static cJSON *s_capabilities, *s_settings;

/** After a refused call: forget an expired token or a binding the cloud no longer knows. */
static bool handle_refusal(int status, const char *code) {
    if (status == 401 && !strcmp(code, "TOKEN_EXPIRED")) {
        yk_account_token_expired();
        return true;  // worth one retry with a new token
    }
    if (status == 401 && !strcmp(code, "DEVICE_NOT_ACTIVATED")) yk_account_unbound_by_server();
    return false;
}

/** 两套部署 · 语音同意, 设备从源头不发: DENIED was kept, so this call with the user's voice in it (or one that sets its
 *  recognition going) asks first with a fresh token, at most every 10 s (yk_voice_consent_held: the token's answer says
 *  voiceConsent). Still DENIED: refused here as the platform would refuse it (403 OPERATION_NOT_ALLOWED, consent
 *  "voice": the caller's *_consent() says VOICE), not one byte of the voice sent. False otherwise: the call goes as ever. */
static bool voice_held(const char *what, const char **code, yk_cloud_consent_t *consent) {
    if (!yk_voice_consent_denied() || !yk_voice_consent_held()) return false;
    printf("YK_CLOUD held %s consent=voice\n", what);
    *code = "OPERATION_NOT_ALLOWED";
    *consent = YK_CLOUD_CONSENT_VOICE;
    return true;
}

static bool audio_type(const char *type) { return type && !strncasecmp(type, "audio/", 6); }

/** A /me answer: into *out, the capabilities and settings, and, with `keep_owner`, the owner. */
static void take_me(const char *body, yk_cloud_me_t *out, bool keep_owner) {
    cJSON *capabilities = NULL, *settings = NULL;
    if (yk_api_me(body, out, &capabilities, &settings)) {
        cJSON_Delete(s_capabilities);
        cJSON_Delete(s_settings);
        s_capabilities = capabilities;
        s_settings = settings;
    }
    if (keep_owner) {
        cJSON *json = cJSON_Parse(body ? body : "");
        yk_account_owner_seen(cJSON_GetObjectItemCaseSensitive(json, "owner"));
        cJSON_Delete(json);
    }
}

esp_err_t yk_cloud_me(yk_cloud_me_t *out, const char **code) { return yk_cloud_me_ex(out, true, code); }

esp_err_t yk_cloud_me_ex(yk_cloud_me_t *out, bool keep_owner, const char **code) {
    memset(out, 0, sizeof(*out));
    for (int attempt = 0; attempt < 2; attempt++) {
        char token[512];
        if (yk_account_token(token, sizeof(token), code) != ESP_OK) return ESP_FAIL;
        yk_http_response_t res;
        if (yk_http_json(HTTP_METHOD_GET, "/device/v1/me", token, NULL, &res) != ESP_OK) {
            *code = "NETWORK";
            return ESP_FAIL;
        }
        if (res.status == 200) {
            take_me(res.body, out, keep_owner);
            yk_http_free(&res);
            return ESP_OK;
        }
        *code = yk_http_error_code(&res);
        int status = res.status;
        yk_http_free(&res);
        if (!handle_refusal(status, *code)) return ESP_FAIL;
    }
    return ESP_FAIL;
}

typedef struct {
    yk_cloud_event_fn on_event;
    void *ctx;
    int events;
    bool precise;  // level 2: refusals as the API names them
    yk_cloud_consent_t consent;  // the last answer's refusal held for want of (yk_api_error_consent), NONE none
} stream_t;

static void on_sse(const char *event, const char *data, void *ctx) {
    stream_t *s = ctx;
    cJSON *json = cJSON_Parse(data);
    s->events++;
    if (s->on_event) s->on_event(event, json, s->ctx);
    cJSON_Delete(json);
}

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/** What has come of the stream: esp_http_client_read() returns it when the client's (short) timeout passes. */
static int read_some(char *buf, int size, void *ctx) {
    const int n = esp_http_client_read((esp_http_client_handle_t)ctx, buf, size);
    return n == -ESP_ERR_HTTP_EAGAIN ? YK_SSE_AGAIN : n;
}

/** When a streaming POST got where (ms, esp_timer), and how far its body got. */
typedef struct {
    int64_t start, open, sent, head;
    yk_sent_t how_far;
} post_t;

/** One streaming POST on `client` (new, or kept open: then the request goes on the same connection), which stays
 *  open for the caller to close. Returns the HTTP status (0 when no response arrived). */
static int stream_on(esp_http_client_handle_t client, const char *path, const uint8_t *body, size_t len,
                     stream_t *stream, const char **code, post_t *p) {
    // A lookup is speech recognition plus a model call; a slow cross-border hop can take ~12 s.
    esp_http_client_set_timeout_ms(client, 30000);
    int status = 0;
    stream->consent = YK_CLOUD_CONSENT_NONE;
    p->start = now_ms();
    esp_err_t err = esp_http_client_open(client, (int)len);
    p->open = now_ms();
    p->how_far = YK_SENT_NONE;
    for (size_t sent = 0; err == ESP_OK && sent < len;) {
        int n = esp_http_client_write(client, (const char *)body + sent, (int)(len - sent > 4096 ? 4096 : len - sent));
        if (n <= 0) err = ESP_FAIL;
        else sent += (size_t)n, p->how_far = sent < len ? YK_SENT_PART : YK_SENT_ALL;
    }
    if (err == ESP_OK && !len) p->how_far = YK_SENT_ALL;
    p->sent = now_ms();
    if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) status = esp_http_client_get_status_code(client);
    p->head = now_ms();
    if (status == 200) {
        yk_sse_t *parser = heap_caps_malloc(sizeof(yk_sse_t), MALLOC_CAP_SPIRAM);
        char *buf = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM);
        if (parser && buf) {
            // esp_http_client_read() waits until its buffer is full or the stream ends, so a lookup's few events
            // (well under 1 KB) all came at the end and 「你说的是」 never showed first. Each read now hands over
            // what came within 200 ms; the stream still ends after 30 s without a byte, as the client's timeout did.
            esp_http_client_set_timeout_ms(client, 200);
            yk_sse_init(parser, on_sse, stream);
            yk_sse_pump(parser, read_some, client, buf, 1024, 30000, now_ms);
        } else {
            *code = "NETWORK";
        }
        free(parser);
        free(buf);
    } else if (status) {
        yk_http_response_t res = {.status = status};
        yk_http_read_body(client, &res);
        *code = stream->precise ? yk_api_error_code(res.body) : yk_http_error_code(&res);
        stream->consent = yk_api_error_consent(res.body);  // why, beside the code (两套部署 · 语音单独同意 V5): never instead
        yk_http_free(&res);
        ESP_LOGW(TAG, "%s refused: HTTP %d %s", path, status, *code);
    } else {
        *code = "NETWORK";
    }
    return status;
}

/** One streaming POST on a connection of its own. Returns the HTTP status (0 when no response arrived). */
static int stream_post(const char *path, const char *token, const char *content_type, const uint8_t *body, size_t len,
                       stream_t *stream, const char **code) {
    esp_http_client_handle_t client = yk_http_client(path, HTTP_METHOD_POST, token, content_type, 30000);
    if (!client) {
        *code = "NETWORK";
        return 0;
    }
    post_t p;
    const int status = stream_on(client, path, body, len, stream, code, &p);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return status;
}

// ---- 问字's kept connection (yk_cloud_hanzi_warm): one, for the app's lookup task ----

#define WARM_KEEP_MS 30000
static esp_http_client_handle_t s_warm;
static int64_t s_warm_ms;
static yk_cloud_consent_t s_hanzi_consent;  // the last lookup's refusal held for want of (yk_cloud_hanzi_consent)

static void drop_client(esp_http_client_handle_t client) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

void yk_cloud_hanzi_cool(void) {
    if (!s_warm) return;
    drop_client(s_warm);
    s_warm = NULL;
}

esp_err_t yk_cloud_hanzi_warm(yk_cloud_me_t *out, const char **code) {
    yk_cloud_hanzi_cool();
    memset(out, 0, sizeof(*out));
    char token[512];
    // 语音同意: DENIED kept, a fresh token now, at the press, before this connection is made (its answer says whether the
    // account agreed since): the lookup at the release then knows, without a second TLS session beside this one.
    if (yk_voice_consent_recheck_due()) yk_voice_consent_held();
    if (yk_account_token(token, sizeof(token), code) != ESP_OK) return ESP_FAIL;
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    const int64_t start = now_ms();
    esp_http_client_handle_t client = yk_http_client("/device/v1/me", HTTP_METHOD_GET, token, NULL, 15000);
    if (!client) {
        *code = "NETWORK";
        return ESP_FAIL;
    }
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK && esp_http_client_fetch_headers(client) < 0) err = ESP_FAIL;
    yk_http_response_t res = {0};
    if (err == ESP_OK) {
        res.status = esp_http_client_get_status_code(client);
        yk_http_read_body(client, &res);  // all of it: only then can the next request go on this connection
    }
    // Kept only when the answer was read to its end and the server did not ask to close (Connection: close).
    const bool keep = err == ESP_OK && esp_http_client_is_complete_data_received(client) &&
                      esp_http_client_is_persistent_connection(client);
    if (res.status == 200) take_me(res.body, out, true);
    else *code = res.status ? yk_http_error_code(&res) : "NETWORK";
    if (res.status) handle_refusal(res.status, *code);
    yk_http_free(&res);
    printf("YK_CLOUD hanzi warm ms=%lld status=%d kept=%d\n", (long long)(now_ms() - start), res.status, keep);
    if (keep) {
        s_warm = client;
        s_warm_ms = now_ms();
    } else {
        drop_client(client);
    }
    return res.status == 200 ? ESP_OK : ESP_FAIL;
}

/** The kept connection for a lookup, or NULL: none, older than WARM_KEEP_MS, or closed meanwhile (readable while
 *  idle means a close or an alert: never sent on). The caller owns it then. */
static esp_http_client_handle_t take_warm(void) {
    esp_http_client_handle_t client = s_warm;
    s_warm = NULL;
    if (!client) return NULL;
    bool alive = now_ms() - s_warm_ms < WARM_KEEP_MS;
    const int fd = esp_http_client_get_socket(client);
    if (alive && fd >= 0) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(fd, &readable);
        struct timeval now = {0};
        alive = select(fd + 1, &readable, NULL, NULL, &now) == 0;
    }
    if (!alive || fd < 0) {
        drop_client(client);
        return NULL;
    }
    return client;
}

/** POST /device/v1/hanzi/lookup with `body` as `type` (a WAV, or the text lookup's JSON), on the kept connection
 *  when there is one. */
static esp_err_t hanzi_post(const char *type, const uint8_t *body, size_t len, yk_cloud_event_fn on_event, void *ctx,
                            const char **code) {
    static const char path[] = "/device/v1/hanzi/lookup";
    const uint8_t *wav = body;
    stream_t stream = {.on_event = on_event, .ctx = ctx};
    s_hanzi_consent = YK_CLOUD_CONSENT_NONE;  // only this lookup's own refusal says it
    if (audio_type(type) && yk_voice_consent_recheck_due()) yk_cloud_hanzi_cool();  // its token: no TLS beside
    if (audio_type(type) && voice_held(path, code, &s_hanzi_consent)) return ESP_FAIL;  // a typed one goes as ever
    for (int attempt = 0; attempt < 2; attempt++) {
        char token[512];
        if (yk_account_token(token, sizeof(token), code) != ESP_OK || yk_http_prepare(code) != ESP_OK) {
            yk_cloud_hanzi_cool();
            return ESP_FAIL;
        }
        esp_http_client_handle_t client = take_warm();
        bool reused = client != NULL;
        if (reused) {  // the same connection: this request's line and headers, the token as it is now
            char url[160], auth[640];
            snprintf(url, sizeof(url), "%s%s", yk_cloud_origin(), path);
            snprintf(auth, sizeof(auth), "Bearer %s", token);
            esp_http_client_set_url(client, url);
            esp_http_client_set_method(client, HTTP_METHOD_POST);
            esp_http_client_set_header(client, "Authorization", auth);
            esp_http_client_set_header(client, "Content-Type", type);
        } else {
            client = yk_http_client(path, HTTP_METHOD_POST, token, type, 30000);
        }
        post_t p = {0};
        int status = client ? stream_on(client, path, wav, len, &stream, code, &p) : 0;
        if (!status && client && yk_send_again(reused, p.how_far)) {
            // The kept connection was gone before the recording was out: all of it again, on a new one.
            ESP_LOGW(TAG, "kept connection closed (sent %d): again on a new one", (int)p.how_far);
            drop_client(client);
            client = yk_http_client(path, HTTP_METHOD_POST, token, type, 30000);
            reused = false;
            status = client ? stream_on(client, path, wav, len, &stream, code, &p) : 0;
        }
        s_hanzi_consent = status ? stream.consent : YK_CLOUD_CONSENT_NONE;
        printf("YK_CLOUD hanzi conn=%s bytes=%u connect_ms=%lld upload_ms=%lld headers_ms=%lld status=%d\n",
               reused ? "reused" : "new", (unsigned)len, (long long)(p.open - p.start), (long long)(p.sent - p.open),
               (long long)(p.head - p.sent), status);
        if (client) drop_client(client);
        else *code = "NETWORK";
        if (status == 200) return stream.events ? ESP_OK : (*code = "NETWORK", ESP_FAIL);
        if (!handle_refusal(status, *code)) return ESP_FAIL;
    }
    return ESP_FAIL;
}

esp_err_t yk_cloud_hanzi_lookup(const uint8_t *wav, size_t len, yk_cloud_event_fn on_event, void *ctx,
                                const char **code) {
    return hanzi_post("audio/wav", wav, len, on_event, ctx, code);
}

esp_err_t yk_cloud_hanzi_text(const char *text, yk_cloud_event_fn on_event, void *ctx, const char **code) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "text", text ? text : "");
    char *json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!json) {
        s_hanzi_consent = YK_CLOUD_CONSENT_NONE;
        *code = "NO_MEMORY";
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = hanzi_post("application/json", (const uint8_t *)json, strlen(json), on_event, ctx, code);
    cJSON_free(json);
    return err;
}

yk_cloud_consent_t yk_cloud_hanzi_consent(void) { return s_hanzi_consent; }

// ---- Level 2: the device API v1 (docs/design/yay-device.md §13.4) ----

bool yk_cloud_has(const char *capability) { return yk_api_has(s_capabilities, capability); }
int yk_cloud_limit(const char *capability, const char *key, int fallback) {
    return yk_api_limit(s_capabilities, capability, key, fallback);
}
bool yk_cloud_allows(const char *capability, const char *list, const char *value) {
    return yk_api_allows(s_capabilities, capability, list, value);
}
bool yk_cloud_setting(const char *key, char *out, size_t size) {
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(s_settings, key);
    if (!value || !size) return false;
    if (cJSON_IsString(value)) {
        snprintf(out, size, "%s", value->valuestring);
        return true;
    }
    char *json = cJSON_PrintUnformatted(value);
    if (!json) return false;
    snprintf(out, size, "%s", json);
    cJSON_free(json);
    return true;
}

/**
 * One call with the app's token, tried again once with a new token when it expired. ESP_OK for a 2xx answer;
 * `res` holds the body either way (yk_http_free), up to `body_max` bytes of it (0: YK_HTTP_BODY_MAX), and `*code` the
 * refusal as the API names it.
 */
/** call_max on `kept`'s connection when it holds one (yk_http_send_kept), else on a new one. `go_on` (NULL: never stops,
 *  as ever): asked before the token and as the request goes (yk_http_send_while); no: STOPPED. */
static esp_err_t call_on(yk_http_kept_t *kept, esp_http_client_method_t method, const char *path,
                         const char *content_type, const uint8_t *body, size_t len, int timeout_ms, size_t body_max,
                         bool (*go_on)(void), yk_http_response_t *res, const char **code) {
    memset(res, 0, sizeof(*res));
    for (int attempt = 0; attempt < 2; attempt++) {
        char token[512];
        if (go_on && !go_on()) {
            *code = "STOPPED";
            return ESP_FAIL;
        }
        if (yk_account_token(token, sizeof(token), code) != ESP_OK) return ESP_FAIL;
        if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
        const esp_err_t sent = kept    ? yk_http_send_kept(kept, method, path, token, content_type, body, len, timeout_ms,
                                                           body_max, res)
                               : go_on ? yk_http_send_while(method, path, token, content_type, body, len, timeout_ms,
                                                            body_max, go_on, res)
                                       : yk_http_send_max(method, path, token, content_type, body, len, timeout_ms, body_max,
                                                          res);
        if (sent != ESP_OK) {
            *code = go_on && sent == ESP_ERR_INVALID_STATE ? "STOPPED" : "NETWORK";
            return ESP_FAIL;
        }
        if (res->status >= 200 && res->status < 300) return ESP_OK;
        *code = yk_api_error_code(res->body);
        ESP_LOGW(TAG, "%s refused: HTTP %d %s", path, res->status, *code);
        if (attempt || !handle_refusal(res->status, *code)) return ESP_FAIL;
        yk_http_free(res);
    }
    return ESP_FAIL;
}
static esp_err_t call_max(esp_http_client_method_t method, const char *path, const char *content_type,
                          const uint8_t *body, size_t len, int timeout_ms, size_t body_max, yk_http_response_t *res,
                          const char **code) {
    return call_on(NULL, method, path, content_type, body, len, timeout_ms, body_max, NULL, res, code);
}
static esp_err_t call(esp_http_client_method_t method, const char *path, const char *content_type, const uint8_t *body,
                      size_t len, int timeout_ms, yk_http_response_t *res, const char **code) {
    return call_max(method, path, content_type, body, len, timeout_ms, 0, res, code);
}
static esp_err_t call_json(esp_http_client_method_t method, const char *path, const char *json, int timeout_ms,
                           yk_http_response_t *res, const char **code) {
    return call(method, path, json ? "application/json" : NULL, (const uint8_t *)json, json ? strlen(json) : 0,
                timeout_ms, res, code);
}

// 两套部署 · 语音单独同意: the last yk_cloud_asr()'s, yk_cloud_file_register()'s, yk_cloud_file_complete()'s and
// yk_cloud_file_transcribe()'s refusal held for want of (yk_cloud_asr_consent, yk_cloud_file_register_consent,
// yk_cloud_file_complete_consent, yk_cloud_file_transcribe_consent), NONE none. Each call sets its own, nothing else does.
static yk_cloud_consent_t s_asr_consent, s_register_consent, s_complete_consent, s_transcribe_consent;
// yk_cloud_asr_warm's connection, made while the user still speaks, for the next yk_cloud_asr()
static yk_http_kept_t s_asr_kept;

/** What call()'s answer said it was held for want of: only an HTTP 403's body (consent.ts VOICE_CONSENT_GATES.device and
 *  .upload, read by yk_api_error_consent), NONE for a success, no answer, any other status. Never the code: that is as
 *  ever. */
static yk_cloud_consent_t refused_for(esp_err_t err, const yk_http_response_t *res) {
    return err != ESP_OK && res->status == 403 ? yk_api_error_consent(res->body) : YK_CLOUD_CONSENT_NONE;
}

esp_err_t yk_cloud_asr(const uint8_t *audio, size_t len, yk_cloud_format_t format, const char *language,
                       yk_cloud_asr_t *out, const char **code) {
    char path[64], lang[16];
    snprintf(path, sizeof(path), "/device/v1/asr%s%s", language ? "?language=" : "",
             language && yk_api_escape(language, lang, sizeof(lang)) ? lang : "");
    if (yk_voice_consent_recheck_due()) yk_cloud_asr_cool();  // its token: no TLS beside (as 问字's)
    if (voice_held("asr", code, &s_asr_consent)) return ESP_FAIL;
    yk_http_response_t res;
    esp_err_t err = call_on(&s_asr_kept, HTTP_METHOD_POST, path,
                            format == YK_CLOUD_OGG_OPUS ? "audio/ogg" : "audio/wav", audio, len, 30000, 0, NULL, &res, code);
    s_asr_consent = refused_for(err, &res);  // why, beside the code: never instead
    if (err == ESP_OK && !yk_api_asr(res.body, out)) {
        *code = "SERVER";
        err = ESP_FAIL;
    }
    yk_http_free(&res);
    return err;
}

yk_cloud_consent_t yk_cloud_asr_consent(void) { return s_asr_consent; }

esp_err_t yk_cloud_asr_warm(yk_cloud_me_t *out, const char **code) {
    yk_cloud_asr_cool();
    memset(out, 0, sizeof(*out));
    char token[512];
    // 语音同意 as 问字's warm: a fresh token now, at the press, before this connection is made
    if (yk_voice_consent_recheck_due()) yk_voice_consent_held();
    if (yk_account_token(token, sizeof(token), code) != ESP_OK) return ESP_FAIL;
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    const int64_t start = now_ms();
    yk_http_response_t res;
    (void)yk_http_kept_warm(&s_asr_kept, "/device/v1/me", token, &res);
    if (res.status == 200) take_me(res.body, out, true);
    else *code = res.status ? yk_http_error_code(&res) : "NETWORK";
    if (res.status) handle_refusal(res.status, *code);
    yk_http_free(&res);
    printf("YK_CLOUD asr warm ms=%lld status=%d kept=%d\n", (long long)(now_ms() - start), res.status,
           s_asr_kept.client != NULL);
    return res.status == 200 ? ESP_OK : ESP_FAIL;
}

void yk_cloud_asr_cool(void) { yk_http_kept_drop(&s_asr_kept); }

/** A streaming POST with the app's token, tried again once when the token expired. */
static esp_err_t stream_call(const char *path, const char *content_type, const uint8_t *body, size_t len, stream_t *s,
                        const char **code) {
    s->precise = true;
    for (int attempt = 0; attempt < 2; attempt++) {
        char token[512];
        if (yk_account_token(token, sizeof(token), code) != ESP_OK) return ESP_FAIL;
        if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
        int status = stream_post(path, token, content_type, body, len, s, code);
        if (status == 200) return s->events ? ESP_OK : (*code = "NETWORK", ESP_FAIL);
        if (!handle_refusal(status, *code)) return ESP_FAIL;
    }
    return ESP_FAIL;
}

esp_err_t yk_cloud_scene(const char *path, const char *content_type, const uint8_t *body, size_t len,
                         yk_cloud_event_fn on_event, void *ctx, const char **code) {
    char full[96];
    snprintf(full, sizeof(full), "/device/v1/%s", path);
    stream_t s = {.on_event = on_event, .ctx = ctx};
    if (audio_type(content_type) && voice_held(full, code, &s.consent)) return ESP_FAIL;  // any scene, a voice in it
    return stream_call(full, content_type, body, len, &s, code);
}

typedef struct {
    yk_cloud_delta_fn on_delta;
    void *ctx;
    yk_cloud_chat_done_t *done;
    bool finished;
    const char *error;
} chat_t;
static void on_chat(const char *event, const cJSON *data, void *ctx) {
    chat_t *c = ctx;
    const char *code = NULL;
    if (!strcmp(event, "done")) c->finished = true;
    if (!yk_api_chat_event(event, data, c->on_delta, c->ctx, c->done, &code)) c->error = code;
}

esp_err_t yk_cloud_chat(const yk_cloud_chat_t *request, yk_cloud_delta_fn on_delta, void *ctx, yk_cloud_chat_done_t *done,
                        const char **code) {
    char *body = yk_api_chat_body(request);
    if (!body) {
        *code = "SERVER";
        return ESP_FAIL;
    }
    chat_t c = {.on_delta = on_delta, .ctx = ctx, .done = done};
    stream_t s = {.on_event = on_chat, .ctx = &c};
    esp_err_t err = stream_call("/device/v1/llm/chat", "application/json", (const uint8_t *)body, strlen(body), &s, code);
    cJSON_free(body);
    const char *end = err == ESP_OK ? yk_api_stream_end(c.finished, c.error) : NULL;
    if (end) {
        *code = end;
        err = ESP_FAIL;
    }
    return err;
}

typedef struct {
    yk_cloud_audio_fn on_audio;
    void *ctx;
    yk_cloud_charge_t *credits;
    bool finished;
    const char *error;
} tts_t;
static void on_tts(const char *event, const cJSON *data, void *ctx) {
    tts_t *t = ctx;
    const char *code = NULL;
    if (!strcmp(event, "done")) t->finished = true;
    if (!yk_api_tts_event(event, data, t->on_audio, t->ctx, t->credits, &code)) t->error = code;
}

esp_err_t yk_cloud_tts(const char *text, const yk_cloud_tts_t *options, yk_cloud_audio_fn on_audio, void *ctx,
                       yk_cloud_charge_t *credits, const char **code) {
    char *body = yk_api_tts_body(text, options);
    if (!body) {
        *code = "SERVER";
        return ESP_FAIL;
    }
    tts_t t = {.on_audio = on_audio, .ctx = ctx, .credits = credits};
    stream_t s = {.on_event = on_tts, .ctx = &t};
    esp_err_t err = stream_call("/device/v1/tts", "application/json", (const uint8_t *)body, strlen(body), &s, code);
    cJSON_free(body);
    const char *end = err == ESP_OK ? yk_api_stream_end(t.finished, t.error) : NULL;
    if (end) {
        *code = end;
        err = ESP_FAIL;
    }
    return err;
}

/** A {file, upload?} answer into `out`; ESP_FAIL with SERVER when it is not one. */
static esp_err_t file_answer(esp_err_t err, yk_http_response_t *res, yk_cloud_file_t *out, const char **code) {
    if (err == ESP_OK && !yk_api_file(res->body, out)) {
        *code = "SERVER";
        err = ESP_FAIL;
    }
    yk_http_free(res);
    return err;
}

esp_err_t yk_cloud_file_register(const yk_cloud_file_info_t *info, yk_cloud_file_t *out, const char **code) {
    s_register_consent = YK_CLOUD_CONSENT_NONE;
    if (((info->kind && !strcmp(info->kind, "recording")) || audio_type(info->content_type)) &&
        voice_held("files", code, &s_register_consent)) {
        if (out) memset(out, 0, sizeof(*out));
        return ESP_FAIL;
    }
    char *body = yk_api_file_body(info);
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_POST, "/device/v1/files", body, 15000, &res, code);
    s_register_consent = refused_for(err, &res);  // why, beside the code: never instead
    cJSON_free(body);
    return file_answer(err, &res, out, code);
}
yk_cloud_consent_t yk_cloud_file_register_consent(void) { return s_register_consent; }

esp_err_t yk_cloud_file_upload(const yk_cloud_part_t *part, yk_cloud_read_fn read, void *ctx, const char **code) {
    // Only ever HTTPS: the URL comes from our platform, and the device sends the recording nowhere else.
    if (!yk_api_https(part->url)) {
        *code = "UPLOAD_REFUSED";
        return ESP_FAIL;
    }
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    // Straight to storage with the signed URL: no token, and exactly the length it was signed for.
    esp_http_client_config_t cfg = {
        .url = part->url,
        .method = HTTP_METHOD_PUT,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 60000,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .keep_alive_enable = false,
        .event_handler = yk_http_on_event,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    uint8_t *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    if (!client || !buf) {
        if (client) esp_http_client_cleanup(client);
        free(buf);
        *code = "NETWORK";
        return ESP_FAIL;
    }
    int status = 0;
    esp_err_t err = esp_http_client_open(client, (int)part->bytes);
    for (int64_t sent = 0; err == ESP_OK && sent < part->bytes;) {
        size_t want = part->bytes - sent > 4096 ? 4096 : (size_t)(part->bytes - sent);
        int n = read(ctx, part->offset + sent, buf, want);
        if (n <= 0 || esp_http_client_write(client, (const char *)buf, n) != n) err = ESP_FAIL;
        else sent += n;
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) status = esp_http_client_get_status_code(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    free(buf);
    if (status >= 200 && status < 300) return ESP_OK;
    *code = status == 403 ? "UPLOAD_REFUSED" : "NETWORK";
    ESP_LOGW(TAG, "part %d not sent: HTTP %d", part->number, status);
    return ESP_FAIL;
}

static esp_err_t file_call(esp_http_client_method_t method, const char *id, const char *action, const char *json,
                           int timeout_ms, yk_cloud_file_t *out, const char **code) {
    char path[160];
    snprintf(path, sizeof(path), "/device/v1/files/%s%s", id, action);
    yk_http_response_t res;
    esp_err_t err = call_json(method, path, json, timeout_ms, &res, code);
    if (!out) {
        yk_http_free(&res);
        return err;
    }
    return file_answer(err, &res, out, code);
}
/** file_call's POST, with what its refusal was held for want of into *consent before the answer goes (refused_for). Its
 *  own, so that file_call stays as it was: the other file calls, Yay's yk_cloud_file_delete among them, built as before. */
static esp_err_t file_post(const char *id, const char *action, const char *json, int timeout_ms, yk_cloud_file_t *out,
                           yk_cloud_consent_t *consent, const char **code) {
    char path[160];
    snprintf(path, sizeof(path), "/device/v1/files/%s%s", id, action);
    yk_http_response_t res;
    const esp_err_t err = call_json(HTTP_METHOD_POST, path, json, timeout_ms, &res, code);
    *consent = refused_for(err, &res);  // why, beside the code: never instead
    if (!out) {
        yk_http_free(&res);
        return err;
    }
    return file_answer(err, &res, out, code);
}
esp_err_t yk_cloud_file_complete(const char *id, yk_cloud_file_t *out, const char **code) {
    // The platform reads the whole file back to check it: hundreds of megabytes for a long recording.
    return file_post(id, "/complete", "{}", 130000, out, &s_complete_consent, code);
}
yk_cloud_consent_t yk_cloud_file_complete_consent(void) { return s_complete_consent; }
esp_err_t yk_cloud_file_status(const char *id, yk_cloud_file_t *out, const char **code) {
    return file_call(HTTP_METHOD_GET, id, "", NULL, 15000, out, code);
}
esp_err_t yk_cloud_file_transcribe(const char *id, const char *language, yk_cloud_file_t *out, const char **code) {
    char body[48];
    if (language) snprintf(body, sizeof(body), "{\"language\":\"%.8s\"}", language);
    else snprintf(body, sizeof(body), "{}");
    if (voice_held("transcribe", code, &s_transcribe_consent)) {  // no voice in it, but it sets recognition going
        if (out) memset(out, 0, sizeof(*out));
        return ESP_FAIL;
    }
    return file_post(id, "/transcribe", body, 15000, out, &s_transcribe_consent, code);
}
yk_cloud_consent_t yk_cloud_file_transcribe_consent(void) { return s_transcribe_consent; }
esp_err_t yk_cloud_file_delete(const char *id, const char **code) {
    return file_call(HTTP_METHOD_DELETE, id, "", NULL, 15000, NULL, code);
}

static esp_err_t data_answer(esp_err_t err, yk_http_response_t *res, yk_cloud_data_item_t *out, const char **code) {
    if (err == ESP_OK && out) {
        cJSON *json = cJSON_Parse(res->body ? res->body : "");
        if (!yk_api_data_item(json, out)) {
            *code = "SERVER";
            err = ESP_FAIL;
        }
        cJSON_Delete(json);
    }
    yk_http_free(res);
    return err;
}
esp_err_t yk_cloud_data_get(const char *collection, const char *key, yk_cloud_data_item_t *out, const char **code) {
    char path[224];
    snprintf(path, sizeof(path), "/device/v1/data/%s/%s", collection, key);
    yk_http_response_t res;
    return data_answer(call_json(HTTP_METHOD_GET, path, NULL, 15000, &res, code), &res, out, code);
}
esp_err_t yk_cloud_data_put(const char *collection, const char *key, const cJSON *value, int version,
                            yk_cloud_data_item_t *out, int *current, const char **code) {
    char path[224];
    snprintf(path, sizeof(path), "/device/v1/data/%s/%s", collection, key);
    char *body = yk_api_data_body(value, version);
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_PUT, path, body, 15000, &res, code);
    cJSON_free(body);
    if (err != ESP_OK && current && !strcmp(*code, "VERSION_CONFLICT")) *current = yk_api_error_number(res.body, "version", -1);
    return data_answer(err, &res, out, code);
}
esp_err_t yk_cloud_data_del(const char *collection, const char *key, int version, const char **code) {
    char path[240];
    if (version >= 0) snprintf(path, sizeof(path), "/device/v1/data/%s/%s?version=%d", collection, key, version);
    else snprintf(path, sizeof(path), "/device/v1/data/%s/%s", collection, key);
    yk_http_response_t res;
    return data_answer(call_json(HTTP_METHOD_DELETE, path, NULL, 15000, &res, code), &res, NULL, code);
}
esp_err_t yk_cloud_data_list(const char *collection, const char *cursor, yk_cloud_data_fn on_item, void *ctx, char *next,
                             size_t next_size, const char **code) {
    char path[480], escaped[400];
    if (cursor && *cursor && yk_api_escape(cursor, escaped, sizeof(escaped)))
        snprintf(path, sizeof(path), "/device/v1/data/%s?cursor=%s", collection, escaped);
    else snprintf(path, sizeof(path), "/device/v1/data/%s", collection);
    if (next && next_size) next[0] = 0;
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_GET, path, NULL, 15000, &res, code);
    if (err == ESP_OK) {
        cJSON *json = cJSON_Parse(res.body ? res.body : "");
        const cJSON *entry;
        cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(json, "items")) {
            yk_cloud_data_item_t item;
            if (!yk_api_data_item(entry, &item)) continue;
            if (on_item) on_item(&item, ctx);
            yk_cloud_data_free(&item);
        }
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(json, "next");
        if (next && next_size && cJSON_IsString(n)) snprintf(next, next_size, "%s", n->valuestring);
        cJSON_Delete(json);
    }
    yk_http_free(&res);
    return err;
}

static esp_err_t delivery_answer(esp_err_t err, yk_http_response_t *res, yk_cloud_delivery_t *out, const char **code) {
    if (err == ESP_OK && out && !yk_api_delivery(res->body, out)) {
        *code = "SERVER";
        err = ESP_FAIL;
    }
    yk_http_free(res);
    return err;
}
esp_err_t yk_cloud_deliver(const yk_cloud_delivery_info_t *info, yk_cloud_delivery_t *out, const char **code) {
    char *body = yk_api_deliver_body(info);
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_POST, "/device/v1/deliver", body, 15000, &res, code);
    cJSON_free(body);
    return delivery_answer(err, &res, out, code);
}
esp_err_t yk_cloud_delivery_status(const char *id, yk_cloud_delivery_t *out, const char **code) {
    char path[128];
    snprintf(path, sizeof(path), "/device/v1/deliveries/%s", id);
    yk_http_response_t res;
    return delivery_answer(call_json(HTTP_METHOD_GET, path, NULL, 15000, &res, code), &res, out, code);
}
esp_err_t yk_cloud_delivery_retry(const char *id, yk_cloud_delivery_t *out, const char **code) {
    char path[128];
    snprintf(path, sizeof(path), "/device/v1/deliveries/%s/retry", id);
    yk_http_response_t res;
    return delivery_answer(call_json(HTTP_METHOD_POST, path, "{}", 15000, &res, code), &res, out, code);
}

esp_err_t yk_cloud_records_push(const cJSON *records, int *accepted, const char **code) {
    cJSON *body = cJSON_CreateObject();
    cJSON_AddItemToObject(body, "records", cJSON_Duplicate(records, true));
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_POST, "/device/v1/records", json, 15000, &res, code);
    cJSON_free(json);
    if (err == ESP_OK && accepted) {
        cJSON *answer = cJSON_Parse(res.body ? res.body : "");
        *accepted = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(answer, "accepted"));
        cJSON_Delete(answer);
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_inbox(const char *since, yk_cloud_inbox_fn on_item, void *ctx, char *now, size_t now_size,
                         const char **code) {
    char path[128], escaped[96];
    if (since && *since && yk_api_escape(since, escaped, sizeof(escaped)))
        snprintf(path, sizeof(path), "/device/v1/inbox?since=%s", escaped);
    else snprintf(path, sizeof(path), "/device/v1/inbox");
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_GET, path, NULL, 15000, &res, code);
    if (err == ESP_OK && !yk_api_inbox(res.body, on_item, ctx, now, now_size)) {
        *code = "SERVER";
        err = ESP_FAIL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_apps_while(const char *layout, const char *lang, int max, bool icon_color, bool (*go_on)(void),
                              char **json, const char **code) {
    *json = NULL;
    char path[128];
    yk_api_apps_path(path, sizeof(path), layout, lang, max, icon_color);
    yk_http_response_t res;  // the newer query's answer up to 48 KB, yk_cloud_apps()'s 32 KB as ever
    const esp_err_t err = call_on(NULL, HTTP_METHOD_GET, path, NULL, NULL, 0, 15000, yk_api_apps_body_max(max, icon_color),
                                  go_on, &res, code);
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_apps_with(const char *layout, const char *lang, int max, bool icon_color, char **json,
                             const char **code) {
    return yk_cloud_apps_while(layout, lang, max, icon_color, NULL, json, code);
}

esp_err_t yk_cloud_apps(const char *layout, const char *lang, char **json, const char **code) {
    return yk_cloud_apps_with(layout, lang, 0, false, json, code);
}

/** A slug or a version as a query value as it is: letters, digits, '.', '-', '_' only (nothing to escape). */
static bool query_safe(const char *s) {
    if (!s || !*s || strlen(s) > 40) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' ||
              *s == '-' || *s == '_'))
            return false;
    return true;
}

esp_err_t yk_cloud_updates(const char *slug, const char *version, const char *layout, char **json, const char **code) {
    *json = NULL;
    if (!query_safe(slug) || !query_safe(version) || (layout && !query_safe(layout))) {
        *code = "BAD_REQUEST";
        return ESP_ERR_INVALID_ARG;
    }
    char path[160];
    snprintf(path, sizeof(path), "/device/v1/updates?slug=%s&version=%s&layout=%s", slug, version,
             layout ? layout : "yaykit-v1");
    yk_http_response_t res;
    const esp_err_t err = call(HTTP_METHOD_GET, path, NULL, NULL, 0, 15000, &res, code);
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_resources(const char *slug, const char *version, const char *layout, char **json, const char **code) {
    *json = NULL;
    if (!query_safe(slug) || !query_safe(version) || (layout && !query_safe(layout))) {
        *code = "BAD_REQUEST";
        return ESP_ERR_INVALID_ARG;
    }
    char path[160];
    snprintf(path, sizeof(path), "/device/v1/resources?slug=%s&version=%s&layout=%s", slug, version,
             layout ? layout : "yaykit-v1");
    yk_http_response_t res;
    const esp_err_t err = call(HTTP_METHOD_GET, path, NULL, NULL, 0, 15000, &res, code);
    if (err != ESP_OK && res.status == 404) *code = "NOT_FOUND";  // a device service from before this request
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_figures(char **json, const char **code) {
    *json = NULL;
    yk_http_response_t res;
    const esp_err_t err = call(HTTP_METHOD_GET, "/device/v1/figures", NULL, NULL, 0, 15000, &res, code);
    if (err != ESP_OK && res.status == 404) *code = "NOT_FOUND";  // a device service from before this request
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_library(const char *lang, char **json, const char **code) {
    *json = NULL;
    const size_t n = lang ? strlen(lang) : 0;
    bool ok = n >= 2 && n <= 15;
    for (size_t i = 0; ok && i < n; i++) ok = isalnum((unsigned char)lang[i]) || lang[i] == '-';
    if (!ok) {
        *code = "BAD_REQUEST";
        return ESP_ERR_INVALID_ARG;
    }
    char path[48];
    snprintf(path, sizeof(path), "/device/v1/library?lang=%s", lang);
    yk_http_response_t res;
    const esp_err_t err = call(HTTP_METHOD_GET, path, NULL, NULL, 0, 15000, &res, code);
    if (err != ESP_OK && res.status == 404) *code = "NOT_FOUND";  // a device service from before this request
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_prepare(const char *yay, const char *layout, char **json, const char **code) {
    *json = NULL;
    if (!query_safe(yay) || (layout && !query_safe(layout))) {
        *code = "BAD_REQUEST";
        return ESP_ERR_INVALID_ARG;
    }
    char path[120];
    snprintf(path, sizeof(path), "/device/v1/prepare?yay=%s&layout=%s", yay, layout ? layout : "yaykit-v1");
    yk_http_response_t res;
    const esp_err_t err = call(HTTP_METHOD_GET, path, NULL, NULL, 0, 15000, &res, code);
    if (err == ESP_OK) {
        *json = res.body;  // the caller's now
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

#define GET_STEP 4096  // yk_cloud_get_while: how much it reads between two looks at go_on

esp_err_t yk_cloud_get_while(const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms,
                             bool (*go_on)(void *ctx), void *ctx, const char **code) {
    *len = 0;
    if (!url || strncmp(url, "https://", 8) || !buf) {
        *code = "BAD_URL";
        return ESP_ERR_INVALID_ARG;
    }
    if (go_on && !go_on(ctx)) {  // told already: no connection for nothing
        *code = "STOPPED";
        return ESP_ERR_INVALID_STATE;
    }
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    const esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = timeout_ms,
        .buffer_size = YK_HTTP_BUFFER(2048),
        .buffer_size_tx = YK_HTTP_BUFFER(1024),
        .keep_alive_enable = false,
        .event_handler = yk_http_on_event,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        *code = "NO_MEM";
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_http_client_open(c, 0);
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_FAIL;
    const int status = err == ESP_OK ? esp_http_client_get_status_code(c) : 0;
    if (err != ESP_OK) {
        *code = "NETWORK";
    } else if (status != 200) {
        *code = "SERVER";
        err = ESP_FAIL;
    } else {
        int n = 0;
        bool stopped = false;
        while (*len < size && !(stopped = go_on && !go_on(ctx))) {
            const size_t left = size - *len, step = go_on && left > GET_STEP ? GET_STEP : left;
            if ((n = esp_http_client_read(c, (char *)buf + *len, (int)step)) <= 0) break;
            *len += (size_t)n;
        }
        char more;
        if (stopped) {
            *code = "STOPPED";
            err = ESP_ERR_INVALID_STATE;
        } else if (n < 0) {
            *code = "NETWORK";
            err = ESP_FAIL;
        } else if (*len == size && esp_http_client_read(c, &more, 1) > 0) {
            *code = "TOO_BIG";
            err = ESP_ERR_INVALID_SIZE;
        }
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "get failed: HTTP %d %s", status, *code);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return err;
}

/** yk_cloud_get_to's answer to a Range: where its Content-Range starts (a response header: only the event sees it). */
typedef struct {
    bool ranged;
    unsigned long long start;
} get_to_range_t;

static esp_err_t get_to_on_event(esp_http_client_event_t *e) {
    get_to_range_t *r = e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && r && e->header_key && e->header_value &&
        !strcasecmp(e->header_key, "Content-Range"))
        r->ranged = sscanf(e->header_value, "bytes %llu-", &r->start) == 1;
    return yk_http_on_event(e);
}

esp_err_t yk_cloud_get_to(const char *url, uint64_t from, uint8_t *buf, size_t size, yk_cloud_piece_fn piece,
                          bool (*go_on)(void *ctx), void *ctx, int timeout_ms, uint64_t *got, const char **code) {
    *got = 0;
    if (!url || strncmp(url, "https://", 8) || !buf || !size || !piece) {
        *code = "BAD_URL";
        return ESP_ERR_INVALID_ARG;
    }
    if (go_on && !go_on(ctx)) {  // told already: no connection for nothing
        *code = "STOPPED";
        return ESP_ERR_INVALID_STATE;
    }
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    get_to_range_t range = {0};
    const esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = timeout_ms,
        .buffer_size = YK_HTTP_BUFFER(2048),
        .buffer_size_tx = YK_HTTP_BUFFER(1024),
        .keep_alive_enable = false,
        .event_handler = get_to_on_event,
        .user_data = &range,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        *code = "NO_MEM";
        return ESP_ERR_NO_MEM;
    }
    if (from) {
        char bytes[40];
        snprintf(bytes, sizeof(bytes), "bytes=%llu-", (unsigned long long)from);
        esp_http_client_set_header(c, "Range", bytes);
    }
    esp_err_t err = esp_http_client_open(c, 0);
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_FAIL;
    const int status = err == ESP_OK ? esp_http_client_get_status_code(c) : 0;
    uint64_t at = 0;  // a 200 is the whole file, from its first byte
    // 206: Content-Range bytes <from>-<last>/<size>. From elsewhere than asked: not this file's next bytes.
    if (status == 206) at = range.ranged && range.start == from ? from : UINT64_MAX;
    if (err != ESP_OK) {
        *code = "NETWORK";
    } else if ((status != 200 && status != 206) || at == UINT64_MAX) {
        *code = "SERVER";
        err = ESP_FAIL;
    } else {
        int n = 0;
        bool stopped = false, refused = false;
        while (!(stopped = go_on && !go_on(ctx))) {
            if ((n = esp_http_client_read(c, (char *)buf, (int)size)) <= 0) break;
            if (!piece(ctx, at, buf, (size_t)n)) {
                refused = true;
                break;
            }
            at += (uint64_t)n;
            *got += (uint64_t)n;
        }
        if (stopped) {
            *code = "STOPPED";
            err = ESP_ERR_INVALID_STATE;
        } else if (refused) {
            *code = "WRITE";
            err = ESP_FAIL;
        } else if (n < 0 || !esp_http_client_is_complete_data_received(c)) {
            *code = "NETWORK";  // cut short: what came stays the caller's, to go on from
            err = ESP_FAIL;
        }
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "get_to failed: HTTP %d %s got=%llu", status, *code, (unsigned long long)*got);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return err;
}

esp_err_t yk_cloud_get(const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms, const char **code) {
    return yk_cloud_get_while(url, buf, size, len, timeout_ms, NULL, NULL, code);
}

esp_err_t yk_cloud_status_text(const char *json, const char **code) {
    yk_http_response_t res;
    esp_err_t err = call_json(HTTP_METHOD_POST, "/device/v1/status", json, 15000, &res, code);
    yk_http_free(&res);
    return err;
}

// R-022 深睡定时醒: Yay's development builds, and its release since 0.3.5 (CONFIG_YAY_DOZE, Yay's main/Kconfig.projbuild).
#if CONFIG_YAY_DEV || CONFIG_YAY_DOZE
esp_err_t yk_cloud_wake(const char *json, int timeout_ms, char **answer, const char **code) {
    *answer = NULL;
    yk_http_response_t res;
    const esp_err_t err = call_json(HTTP_METHOD_POST, "/device/v1/wake", json, timeout_ms, &res, code);
    if (err == ESP_OK) {
        *answer = res.body;  // PSRAM (yk_http's): the caller's to free()
        res.body = NULL;
    }
    yk_http_free(&res);
    return err;
}

esp_err_t yk_cloud_wake_pass(const char *pass, const char *json, int timeout_ms, char **answer, const char **code) {
    *answer = NULL;
    *code = "-";
    if (!pass || !pass[0] || !json) {
        *code = "BAD_REQUEST";
        return ESP_ERR_INVALID_ARG;
    }
    if (yk_http_prepare(code) != ESP_OK) return ESP_FAIL;
    yk_http_response_t res;
    memset(&res, 0, sizeof(res));
    // The pass as the bearer, for this route alone. No token fetched, none dropped: a pass the service no longer takes
    // (401 TOKEN_EXPIRED) says nothing of the device's token, so handle_refusal is not asked; the caller gets one then.
    if (yk_http_send_max(HTTP_METHOD_POST, "/device/v1/wake", pass, "application/json", (const uint8_t *)json,
                         strlen(json), timeout_ms, 0, &res) != ESP_OK) {
        *code = "NETWORK";
        yk_http_free(&res);
        return ESP_FAIL;
    }
    if (res.status >= 200 && res.status < 300) {
        *answer = res.body;  // PSRAM (yk_http's): the caller's to free()
        res.body = NULL;
        yk_http_free(&res);
        return ESP_OK;
    }
    *code = yk_api_error_code(res.body);
    ESP_LOGW(TAG, "/device/v1/wake with its pass refused: HTTP %d %s", res.status, *code);  // never the pass itself
    yk_http_free(&res);
    return ESP_FAIL;
}
#endif

esp_err_t yk_cloud_status(const cJSON *report, const char **code) {
    char *json = cJSON_PrintUnformatted(report);
    const esp_err_t err = yk_cloud_status_text(json, code);
    cJSON_free(json);
    return err;
}
