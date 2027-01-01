// Internal HTTPS helpers of yaykit_cloud.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_client.h"
#include "sdkconfig.h"

/** A client's buffer of `n` bytes, or CONFIG_YK_CLOUD_HTTP_BUFFER_MIN when that is more. */
#define YK_HTTP_BUFFER(n) ((n) > CONFIG_YK_CLOUD_HTTP_BUFFER_MIN ? (n) : CONFIG_YK_CLOUD_HTTP_BUFFER_MIN)

typedef struct {
    int status;
    char *body;  // NUL-terminated, PSRAM; NULL when empty
    size_t len;
} yk_http_response_t;

/** esp_http_client's event handler for every client yaykit_cloud makes: notes whether its connection opened
 *  (yk_cloud_reach). */
esp_err_t yk_http_on_event(esp_http_client_event_t *event);
/** App identity sent with every request (X-Yaykit-App / X-Yaykit-Firmware). */
void yk_http_set_app(const char *app, const char *version);
/** Bluetooth off (HTTPS needs its internal RAM) and Wi-Fi up. Sets *code to NO_WIFI on failure, or to LINK when Bluetooth
 *  came on while it waited for Wi-Fi: nothing is sent then, and the link is left alone. */
esp_err_t yk_http_prepare(const char **code);
/** A client for origin + path with the common headers; NULL when out of memory. */
esp_http_client_handle_t yk_http_client(const char *path, esp_http_client_method_t method, const char *bearer,
                                        const char *content_type, int timeout_ms);
/** Small JSON request (body may be NULL). Fills `out`; ESP_FAIL only when no response arrived. */
esp_err_t yk_http_json(esp_http_client_method_t method, const char *path, const char *bearer, const char *json,
                       yk_http_response_t *out);
/** Any request with a body of `content_type` (may be NULL); fills `out`. ESP_FAIL only when no response arrived. */
esp_err_t yk_http_send(esp_http_client_method_t method, const char *path, const char *bearer, const char *content_type,
                       const uint8_t *body, size_t body_len, int timeout_ms, yk_http_response_t *out);
/** An answer's body is read up to this many bytes, the rest dropped (a file registration lists up to 16 signed part
 *  URLs, ~700 bytes each). */
#define YK_HTTP_BODY_MAX (32 * 1024)
/** yk_http_send reading up to `body_max` bytes of the answer (0: YK_HTTP_BODY_MAX), its buffer as big, in PSRAM: for the
 *  one request whose answer may be longer (yk_cloud_apps_with, Yay 0.3.4: yk_api_apps_body_max). */
esp_err_t yk_http_send_max(esp_http_client_method_t method, const char *path, const char *bearer,
                           const char *content_type, const uint8_t *body, size_t body_len, int timeout_ms,
                           size_t body_max, yk_http_response_t *out);
/** yk_http_send_max for one of the background's that can come again (Yay 0.3.10: the store's list, the shared folders'
 *  check, as Bluetooth is asked for): `go_on` is asked before connecting, once connected, every 250 ms while
 *  the answer is awaited and every 4 KB of it; when it says no the connection closes there, ESP_ERR_INVALID_STATE and
 *  nothing in `out`. The connection's making itself (DNS, TCP, the TLS handshake: seconds) cannot be stopped. */
esp_err_t yk_http_send_while(esp_http_client_method_t method, const char *path, const char *bearer,
                             const char *content_type, const uint8_t *body, size_t body_len, int timeout_ms,
                             size_t body_max, bool (*go_on)(void), yk_http_response_t *out);
/** Reads the rest of a response body (at most YK_HTTP_BODY_MAX, 32 KB) into `out`. */
void yk_http_read_body(esp_http_client_handle_t client, yk_http_response_t *out);
/** The same up to `body_max` bytes (0: YK_HTTP_BODY_MAX). */
void yk_http_read_body_max(esp_http_client_handle_t client, yk_http_response_t *out, size_t body_max);
void yk_http_free(yk_http_response_t *response);
/** How much of a request's body went out. */
typedef enum { YK_HTTP_SENT_NONE, YK_HTTP_SENT_PART, YK_HTTP_SENT_ALL } yk_http_sent_t;
/** The length of `path` a log line names: up to /device/v1/<kind>, never a data key or a query (they are the app's and
 *  may hold what a user wrote, F-03). */
int yk_http_path_kind_len(const char *path);

/** A connection made ahead of a request (yk_cloud_asr_warm: while the user still speaks) and kept for it. */
typedef struct {
    esp_http_client_handle_t client;
    int64_t since_ms;  // when it was left idle
} yk_http_kept_t;
/** A kept connection is used this long after it was made; older, a new one is. */
#define YK_HTTP_KEEP_MS 30000
/** GET `path` (/device/v1/me: the token checked, the credits read) on a new connection, kept in `kept` for the next
 *  yk_http_send_kept() when the answer was read to its end, the server did not ask to close, and TLS's buffers are in
 *  PSRAM (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC); closed otherwise. A connection kept before is closed first. Fills `out`;
 *  ESP_FAIL only when no answer arrived. */
esp_err_t yk_http_kept_warm(yk_http_kept_t *kept, const char *path, const char *bearer, yk_http_response_t *out);
/** yk_http_send_max on `kept`'s connection when it is still good (younger than YK_HTTP_KEEP_MS, nothing readable while
 *  idle, Bluetooth off), else on a new one; a kept one that turns out closed before the body was all out: all of it
 *  again once on a new one, never after. The connection is closed after the answer either way. Prints YK_HTTP up
 *  conn=reused|new for a body of 16 KB and more. One request at a time per `kept` (from any task, never two at once). */
esp_err_t yk_http_send_kept(yk_http_kept_t *kept, esp_http_client_method_t method, const char *path,
                            const char *bearer, const char *content_type, const uint8_t *body, size_t body_len,
                            int timeout_ms, size_t body_max, yk_http_response_t *out);
/** Closes `kept`'s connection without sending anything. Nothing when there is none. */
void yk_http_kept_drop(yk_http_kept_t *kept);

/** The API's {"error":"CODE"} as one of the stable codes in yaykit_cloud.h / yaykit_account.h, else "SERVER". */
const char *yk_http_error_code(const yk_http_response_t *response);
