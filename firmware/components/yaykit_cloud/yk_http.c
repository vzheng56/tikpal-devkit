#include "yk_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"
#include "yaykit_cloud.h"
#include "yaykit_link.h"
#include "yaykit_wifi.h"

static const char *TAG = "yk_http";
static const char *app_slug = "", *app_version = "";
static volatile int s_reach;           // yk_cloud_reach_t
static void *volatile s_opened;        // the client whose connection opened last

esp_err_t yk_http_on_event(esp_http_client_event_t *e) {
    if (e->event_id == HTTP_EVENT_ON_CONNECTED) {
        s_opened = e->client;
        s_reach = YK_CLOUD_REACH_OK;
    } else if (e->event_id == HTTP_EVENT_ERROR && e->client != s_opened) {
        s_reach = YK_CLOUD_REACH_FAILED;  // it never opened (an error after it had is not the network's)
    }
    return ESP_OK;
}

int yk_cloud_reach(void) { return s_reach; }

void yk_http_set_app(const char *app, const char *version) {
    app_slug = app ? app : "";
    app_version = version ? version : "";
}

esp_err_t yk_http_prepare(const char **code) {
    // BLE (~100 KB of internal RAM) and a TLS session do not fit together; the phone has had its turn.
    if (yk_link_ble_active()) yk_link_ble_stop();
    if (!yk_wifi_wait_connected(20000)) {
        if (code) *code = "NO_WIFI";
        return ESP_ERR_TIMEOUT;
    }
    // Bluetooth came on during that wait (up to 20 s): this phone has not had its turn, and it is here to set Wi-Fi up.
    if (yk_link_ble_active()) {
        if (code) *code = "LINK";
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

esp_http_client_handle_t yk_http_client(const char *path, esp_http_client_method_t method, const char *bearer,
                                        const char *content_type, int timeout_ms) {
    char url[512];
    snprintf(url, sizeof(url), "%s%s", yk_cloud_origin(), path);
    esp_http_client_config_t cfg = {
        .url = url,
        .method = method,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = timeout_ms,
        .buffer_size = YK_HTTP_BUFFER(2048),
        .buffer_size_tx = YK_HTTP_BUFFER(1536),
        .keep_alive_enable = false,
        .event_handler = yk_http_on_event,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return NULL;
    if (s_opened == client) s_opened = NULL;  // a new client where an old one was
    esp_http_client_set_header(client, "X-Yaykit-App", app_slug);
    esp_http_client_set_header(client, "X-Yaykit-Firmware", app_version);
    esp_http_client_set_header(client, "Accept", "application/json, text/event-stream");
    if (content_type) esp_http_client_set_header(client, "Content-Type", content_type);
    if (bearer) {
        char auth[640];
        snprintf(auth, sizeof(auth), "Bearer %s", bearer);
        esp_http_client_set_header(client, "Authorization", auth);
    }
    return client;
}

/** The body read (up to `max` bytes) and the request, shared by the functions below and inlined into each: every one
 *  of them keeps its own frame as before, none calls another (yk_http_send_max came in 0.3.4; no path got deeper). */
static inline __attribute__((always_inline)) void http_read_body(esp_http_client_handle_t client,
                                                                 yk_http_response_t *out, size_t max) {
    char *buf = heap_caps_malloc(max + 1, MALLOC_CAP_SPIRAM);
    if (!buf) return;
    size_t len = 0;
    int n;
    while (len < max && (n = esp_http_client_read(client, buf + len, max - len)) > 0) len += n;
    buf[len] = 0;
    out->body = buf;
    out->len = len;
}

void yk_http_read_body_max(esp_http_client_handle_t client, yk_http_response_t *out, size_t body_max) {
    http_read_body(client, out, body_max ? body_max : YK_HTTP_BODY_MAX);
}

void yk_http_read_body(esp_http_client_handle_t client, yk_http_response_t *out) {
    http_read_body(client, out, YK_HTTP_BODY_MAX);
}

/** A body this long and longer is an upload (a recording, a file): its connect, write and wait for the answer are timed
 *  and printed (YK_HTTP up), as 问字's are (YK_CLOUD hanzi). An app on 12-03 took 45 s for 8 s of speech, 43 of them
 *  before the device service had the body: this line says which of the three it was. */
#define YK_HTTP_UP_TIMED 16384

/** How much of `path` a log line names: /device/v1/<kind> only. What follows (a data key, a query) is the app's and may
 *  hold what a user wrote (F-03). */
int yk_http_path_kind_len(const char *path) {
    int slashes = 0, n = 0;
    for (; path[n] && path[n] != '?'; n++)
        if (path[n] == '/' && ++slashes == 4) break;
    return n;
}

/** One request on `client` (new, or kept: its line and headers already set), which stays open for the caller.
 *  *how_far: how much of the body went out. Inlined into each caller (their frames as before, see http_read_body). */
static inline __attribute__((always_inline)) esp_err_t send_on(esp_http_client_handle_t client, const char *path,
                                                               bool reused, const uint8_t *body, size_t body_len,
                                                               size_t body_max, yk_http_response_t *out,
                                                               yk_http_sent_t *how_far) {
    memset(out, 0, sizeof(*out));
    *how_far = YK_HTTP_SENT_NONE;
    const int64_t start = esp_timer_get_time();
    esp_err_t err = esp_http_client_open(client, (int)body_len);
    const int64_t open = esp_timer_get_time();
    for (size_t sent = 0; err == ESP_OK && sent < body_len;) {
        int n = esp_http_client_write(client, (const char *)body + sent, (int)(body_len - sent > 4096 ? 4096 : body_len - sent));
        if (n <= 0) err = ESP_FAIL;
        else sent += (size_t)n, *how_far = sent < body_len ? YK_HTTP_SENT_PART : YK_HTTP_SENT_ALL;
    }
    if (err == ESP_OK && !body_len) *how_far = YK_HTTP_SENT_ALL;
    const int64_t written = esp_timer_get_time();
    if (err == ESP_OK && esp_http_client_fetch_headers(client) < 0) err = ESP_FAIL;
    const int64_t head = esp_timer_get_time();
    const int kind = yk_http_path_kind_len(path);
    if (err == ESP_OK) {
        out->status = esp_http_client_get_status_code(client);
        http_read_body(client, out, body_max);
    } else {
        ESP_LOGW(TAG, "%.*s failed: %s", kind, path, esp_err_to_name(err));
    }
    if (body_len >= YK_HTTP_UP_TIMED)
        printf("YK_HTTP up path=%.*s conn=%s bytes=%u connect_ms=%lld upload_ms=%lld headers_ms=%lld status=%d\n", kind,
               path, reused ? "reused" : "new", (unsigned)body_len, (long long)(open - start) / 1000,
               (long long)(written - open) / 1000, (long long)(head - written) / 1000, out->status);
    return err;
}

static inline __attribute__((always_inline)) esp_err_t http_send(esp_http_client_method_t method, const char *path,
                                                                 const char *bearer, const char *content_type,
                                                                 const uint8_t *body, size_t body_len, int timeout_ms,
                                                                 size_t body_max, yk_http_response_t *out) {
    memset(out, 0, sizeof(*out));
    esp_http_client_handle_t client = yk_http_client(path, method, bearer, content_type, timeout_ms);
    if (!client) return ESP_ERR_NO_MEM;
    yk_http_sent_t how_far;
    const esp_err_t err = send_on(client, path, false, body, body_len, body_max, out, &how_far);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return err == ESP_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t yk_http_json(esp_http_client_method_t method, const char *path, const char *bearer, const char *json,
                       yk_http_response_t *out) {
    return yk_http_send(method, path, bearer, json ? "application/json" : NULL, (const uint8_t *)json,
                        json ? strlen(json) : 0, 15000, out);
}

esp_err_t yk_http_send(esp_http_client_method_t method, const char *path, const char *bearer, const char *content_type,
                       const uint8_t *body, size_t body_len, int timeout_ms, yk_http_response_t *out) {
    return http_send(method, path, bearer, content_type, body, body_len, timeout_ms, YK_HTTP_BODY_MAX, out);
}

esp_err_t yk_http_send_max(esp_http_client_method_t method, const char *path, const char *bearer,
                           const char *content_type, const uint8_t *body, size_t body_len, int timeout_ms,
                           size_t body_max, yk_http_response_t *out) {
    return http_send(method, path, bearer, content_type, body, body_len, timeout_ms,
                body_max ? body_max : YK_HTTP_BODY_MAX, out);
}

// ---- A connection made ahead and kept for the next request (yk_cloud_asr_warm) ----

static int64_t ms_now(void) { return esp_timer_get_time() / 1000; }

static void drop(esp_http_client_handle_t client) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

// ---- One that can be told to stop (Yay 0.3.10) ----

#define STOP_LOOK_MS 250   // while the answer is awaited
#define STOP_PIECE 4096    // of the answer, between two looks

/** Something to read on `client`'s socket, the answer on its way: ESP_ERR_INVALID_STATE once `go_on` says no, ESP_FAIL when
 *  nothing came in `timeout_ms`. */
static __attribute__((noinline)) esp_err_t answer_comes(esp_http_client_handle_t client, int timeout_ms, bool (*go_on)(void)) {
    const int fd = esp_http_client_get_socket(client);
    const int64_t t0 = ms_now();
    while (go_on()) {
        if (fd < 0) return ESP_OK;  // no socket to look at: read as ever
        if (ms_now() - t0 >= timeout_ms) return ESP_FAIL;
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(fd, &readable);
        struct timeval tv = {.tv_sec = 0, .tv_usec = STOP_LOOK_MS * 1000};
        const int n = select(fd + 1, &readable, NULL, NULL, &tv);
        if (n) return n > 0 ? ESP_OK : ESP_FAIL;
    }
    return ESP_ERR_INVALID_STATE;
}

/** http_read_body in pieces, `go_on` asked before each. */
static __attribute__((noinline)) esp_err_t read_body_while(esp_http_client_handle_t client, yk_http_response_t *out,
                                                           size_t max, bool (*go_on)(void)) {
    char *buf = heap_caps_malloc(max + 1, MALLOC_CAP_SPIRAM);
    if (!buf) return ESP_OK;  // as http_read_body: the status without its body
    size_t len = 0;
    int n = 1;
    while (len < max && n > 0) {
        if (!go_on()) {
            free(buf);
            return ESP_ERR_INVALID_STATE;
        }
        n = esp_http_client_read(client, buf + len, (int)(max - len > STOP_PIECE ? STOP_PIECE : max - len));
        if (n > 0) len += (size_t)n;
    }
    buf[len] = 0;
    out->body = buf;
    out->len = len;
    return ESP_OK;
}

esp_err_t yk_http_send_while(esp_http_client_method_t method, const char *path, const char *bearer,
                             const char *content_type, const uint8_t *body, size_t body_len, int timeout_ms,
                             size_t body_max, bool (*go_on)(void), yk_http_response_t *out) {
    memset(out, 0, sizeof(*out));
    if (!body_max) body_max = YK_HTTP_BODY_MAX;
    if (!go_on()) return ESP_ERR_INVALID_STATE;  // told already: no connection for nothing
    esp_http_client_handle_t client = yk_http_client(path, method, bearer, content_type, timeout_ms);
    if (!client) return ESP_ERR_NO_MEM;
    const int64_t t0 = ms_now();
    esp_err_t err = esp_http_client_open(client, (int)body_len) == ESP_OK ? ESP_OK : ESP_FAIL;
    if (err == ESP_OK && !go_on()) err = ESP_ERR_INVALID_STATE;  // before its body: the service has none of it
    for (size_t sent = 0; err == ESP_OK && sent < body_len;) {
        const int n = esp_http_client_write(client, (const char *)body + sent, (int)(body_len - sent));
        if (n <= 0) err = ESP_FAIL;
        else sent += (size_t)n;
    }
    if (err == ESP_OK) err = answer_comes(client, timeout_ms, go_on);
    if (err == ESP_OK && esp_http_client_fetch_headers(client) < 0) err = ESP_FAIL;
    if (err == ESP_OK) {
        out->status = esp_http_client_get_status_code(client);
        err = read_body_while(client, out, body_max, go_on);
    }
    drop(client);
    if (err == ESP_OK) return ESP_OK;
    out->status = 0;
    const int kind = yk_http_path_kind_len(path);
    if (err == ESP_ERR_INVALID_STATE) printf("YK_HTTP stopped path=%.*s ms=%lld\n", kind, path, (long long)(ms_now() - t0));
    else ESP_LOGW(TAG, "%.*s failed", kind, path);
    return err;
}

void yk_http_kept_drop(yk_http_kept_t *kept) {
    esp_http_client_handle_t client = __atomic_exchange_n(&kept->client, NULL, __ATOMIC_ACQ_REL);
    if (client) drop(client);
}

/** `kept`'s connection for this request, or NULL: none, idle longer than YK_HTTP_KEEP_MS, Bluetooth on meanwhile (the two
 *  do not fit in internal RAM, yk_http_prepare), or readable while idle (a close or an alert: never sent on). The caller
 *  owns it then. */
static __attribute__((noinline)) esp_http_client_handle_t take(yk_http_kept_t *kept) {
    esp_http_client_handle_t client = __atomic_exchange_n(&kept->client, NULL, __ATOMIC_ACQ_REL);
    if (!client) return NULL;
    bool alive = ms_now() - kept->since_ms < YK_HTTP_KEEP_MS && !yk_link_ble_active();
    const int fd = esp_http_client_get_socket(client);
    if (alive && fd >= 0) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(fd, &readable);
        struct timeval now = {0};
        alive = select(fd + 1, &readable, NULL, NULL, &now) == 0;
    }
    if (!alive || fd < 0) {
        drop(client);
        return NULL;
    }
    return client;
}

esp_err_t yk_http_kept_warm(yk_http_kept_t *kept, const char *path, const char *bearer, yk_http_response_t *out) {
    yk_http_kept_drop(kept);
    esp_http_client_handle_t client = yk_http_client(path, HTTP_METHOD_GET, bearer, NULL, 15000);
    if (!client) {
        memset(out, 0, sizeof(*out));
        return ESP_ERR_NO_MEM;
    }
    yk_http_sent_t how_far;
    const esp_err_t err = send_on(client, path, false, NULL, 0, YK_HTTP_BODY_MAX, out, &how_far);
#if CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
    // Kept only when the answer was read to its end and the server did not ask to close (Connection: close); and only
    // with TLS's buffers in PSRAM: else its ~20 KB of internal RAM would stay taken through the recording.
    if (err == ESP_OK && esp_http_client_is_complete_data_received(client) &&
        esp_http_client_is_persistent_connection(client)) {
        kept->since_ms = ms_now();
        esp_http_client_handle_t before = __atomic_exchange_n(&kept->client, client, __ATOMIC_ACQ_REL);
        if (before) drop(before);  // another warm's, at the same time: one kept
        return ESP_OK;
    }
#endif
    drop(client);
    return err == ESP_OK ? ESP_OK : ESP_FAIL;
}

/** The same connection: this request's line and headers, the token as it is now. Its own frame (the two buffers), gone
 *  before the request: the upload's TLS runs on no more stack than a new connection's did. */
static __attribute__((noinline)) void reuse(esp_http_client_handle_t client, esp_http_client_method_t method,
                                            const char *path, const char *bearer, const char *content_type,
                                            int timeout_ms) {
    char url[512], auth[640];
    snprintf(url, sizeof(url), "%s%s", yk_cloud_origin(), path);
    esp_http_client_set_url(client, url);
    esp_http_client_set_method(client, method);
    esp_http_client_set_timeout_ms(client, timeout_ms);
    if (content_type) esp_http_client_set_header(client, "Content-Type", content_type);
    if (bearer) {
        snprintf(auth, sizeof(auth), "Bearer %s", bearer);
        esp_http_client_set_header(client, "Authorization", auth);
    }
}

esp_err_t yk_http_send_kept(yk_http_kept_t *kept, esp_http_client_method_t method, const char *path,
                            const char *bearer, const char *content_type, const uint8_t *body, size_t body_len,
                            int timeout_ms, size_t body_max, yk_http_response_t *out) {
    if (!body_max) body_max = YK_HTTP_BODY_MAX;
    for (int attempt = 0; attempt < 2; attempt++) {
        esp_http_client_handle_t client = attempt ? NULL : take(kept);
        const bool reused = client != NULL;
        if (reused) {
            reuse(client, method, path, bearer, content_type, timeout_ms);
        } else {
            client = yk_http_client(path, method, bearer, content_type, timeout_ms);
            if (!client) {
                memset(out, 0, sizeof(*out));
                return ESP_ERR_NO_MEM;
            }
        }
        yk_http_sent_t how_far;
        const esp_err_t err = send_on(client, path, reused, body, body_len, body_max, out, &how_far);
        drop(client);  // never kept after: Bluetooth may come back right after a recognition (an app, 12-03)
        if (err == ESP_OK) return ESP_OK;
        // The kept connection was gone before the body was all out: all of it again, once, on a new one. Never after it
        // was (the service may have it, and a recognition is paid for), never a new one's (yk_send_again).
        if (!reused || how_far == YK_HTTP_SENT_ALL) return ESP_FAIL;
        ESP_LOGW(TAG, "kept connection closed (sent %d): again on a new one", (int)how_far);
        yk_http_free(out);
    }
    return ESP_FAIL;
}

// ---- Several small public files on one connection (yk_cloud_get_on) ----

#define LINE_QUIET_MS 10000  // a connection kept that says nothing so long is taken for dead (the new one has all its time)

void yk_cloud_line_end(yk_cloud_line_t *line) {
    if (line->client) drop(line->client);
    line->client = NULL;
}

/** One file on `client`, opened or still open. *whole: the answer read to its end. The codes are yk_cloud_get's, and
 *  STOPPED (ESP_ERR_INVALID_STATE): `go_on` said no, as the handshake ended or before the next 4 KB. */
static esp_err_t get_file(esp_http_client_handle_t client, uint8_t *buf, size_t size, size_t *len, bool *whole,
                          bool (*go_on)(void *ctx), void *ctx, const char **code) {
    *len = 0;
    *whole = false;
    const bool open = esp_http_client_open(client, 0) == ESP_OK;
    if (open && go_on && !go_on(ctx)) {
        *code = "STOPPED";
        return ESP_ERR_INVALID_STATE;
    }
    if (!open || esp_http_client_fetch_headers(client) < 0) {
        *code = "NETWORK";
        return ESP_FAIL;
    }
    if (esp_http_client_get_status_code(client) != 200) {
        *code = "SERVER";
        return ESP_FAIL;
    }
    int n = 1;
    while (*len < size && n > 0) {
        if (go_on && !go_on(ctx)) {
            *code = "STOPPED";
            return ESP_ERR_INVALID_STATE;
        }
        const size_t left = size - *len, step = go_on && left > STOP_PIECE ? STOP_PIECE : left;
        if ((n = esp_http_client_read(client, (char *)buf + *len, (int)step)) > 0) *len += (size_t)n;
    }
    char more;
    if (n < 0) {
        *code = "NETWORK";
        return ESP_FAIL;
    }
    if (*len == size && esp_http_client_read(client, &more, 1) > 0) {
        *code = "TOO_BIG";
        return ESP_ERR_INVALID_SIZE;
    }
    *whole = esp_http_client_is_complete_data_received(client);
    return ESP_OK;
}

/** The line's connection for a file of `origin` (`n` characters of it), or NULL and nothing left open. */
static esp_http_client_handle_t line_take(yk_cloud_line_t *line, const char *origin, size_t n) {
    yk_http_kept_t kept = {.client = line->client, .since_ms = line->since_ms};
    line->client = NULL;
    if (!kept.client) return NULL;
    if (yk_wifi_state() == YK_WIFI_CONNECTED && n < sizeof(line->origin) && !strncmp(line->origin, origin, n) && !line->origin[n])
        return take(&kept);
    yk_http_kept_drop(&kept);
    return NULL;
}

esp_err_t yk_cloud_get_on(yk_cloud_line_t *line, const char *url, uint8_t *buf, size_t size, size_t *len, int timeout_ms,
                          bool (*go_on)(void *ctx), void *ctx, const char **code) {
    *len = 0;
    if (!url || strncmp(url, "https://", 8) || !buf) {
        *code = "BAD_URL";
        return ESP_ERR_INVALID_ARG;
    }
    const size_t origin = 8 + strcspn(url + 8, "/?#");
    esp_http_client_handle_t client = line_take(line, url, origin);
    esp_err_t err;
    bool whole;
    if (client) {
        whole = false;
        *code = "NETWORK";
        esp_http_client_set_timeout_ms(client, timeout_ms < LINE_QUIET_MS ? timeout_ms : LINE_QUIET_MS);
        err = esp_http_client_set_url(client, url) == ESP_OK
                  ? get_file(client, buf, size, len, &whole, go_on, ctx, code) : ESP_FAIL;
        if (err == ESP_ERR_INVALID_STATE) {  // told to stop: closed, no new one for it
            drop(client);
            return err;
        }
        // The file's answer, not the connection's (408: its time ran out): the same on a new one, not asked again
        const int status = err == ESP_OK || !strcmp(*code, "NETWORK") ? 0 : esp_http_client_get_status_code(client);
        if (!strcmp(*code, "TOO_BIG") || (status >= 400 && status < 500 && status != 408)) {
            ESP_LOGW(TAG, "get failed: HTTP %d %s", status, *code);
            drop(client);
            return err;
        }
        if (err != ESP_OK || !whole) {  // closed by the server meanwhile, or worse: as if there had been none
            ESP_LOGW(TAG, "get: the connection kept was closed, on a new one");
            drop(client);
            client = NULL;
            *len = 0;
        }
    }
    if (!client) {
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
            .keep_alive_enable = false,  // (TCP's own probes: the connection is kept open all the same)
            .event_handler = yk_http_on_event,
        };
        if (!(client = esp_http_client_init(&cfg))) {
            *code = "NO_MEM";
            return ESP_ERR_NO_MEM;
        }
        line->opened++;
        err = get_file(client, buf, size, len, &whole, go_on, ctx, code);
        if (err != ESP_OK) ESP_LOGW(TAG, "get failed: HTTP %d %s", esp_http_client_get_status_code(client), *code);
    }
    line->files += err == ESP_OK;
#if CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
    // Left open as yk_http_kept_warm's is: read to its end, no Connection: close, and TLS's buffers in PSRAM.
    if (err == ESP_OK && whole && origin < sizeof(line->origin) && esp_http_client_is_persistent_connection(client)) {
        memcpy(line->origin, url, origin);
        line->origin[origin] = 0;
        line->since_ms = ms_now();
        line->client = client;
        return ESP_OK;
    }
#endif
    drop(client);
    return err;
}

void yk_http_free(yk_http_response_t *response) {
    free(response->body);
    response->body = NULL;
    response->len = 0;
}

const char *yk_http_error_code(const yk_http_response_t *response) {
    static const char *const known[] = {
        "TOKEN_EXPIRED",         "DEVICE_NOT_ACTIVATED", "OPERATION_NOT_ALLOWED", "CREDITS_EXHAUSTED",
        "RATE_LIMITED",          "VOICE_BUSY",           "SERVICE_BUSY",          "CONTENT_BLOCKED",
        "DEVICE_OWNED_BY_OTHER", "CLAIM_INVALID",        "SIGNATURE_INVALID",     "APP_NOT_ENABLED",
        "CHALLENGE_INVALID",
    };
    const char *code = "SERVER";
    cJSON *json = response->body ? cJSON_Parse(response->body) : NULL;
    const cJSON *error = cJSON_GetObjectItemCaseSensitive(json, "error");
    if (cJSON_IsString(error)) {
        if (!strncmp(error->valuestring, "AUDIO_", 6)) code = "AUDIO";
        for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
            if (!strcmp(error->valuestring, known[i])) code = known[i];
    }
    cJSON_Delete(json);
    return code;
}
