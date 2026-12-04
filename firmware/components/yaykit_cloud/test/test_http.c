// Host test for yk_http_prepare (yk_http.c itself, on test/stub): what stands between a request and its TLS. Bluetooth on as
// the request comes: the phone has had its turn, it is stopped. Bluetooth on after that, during the wait for Wi-Fi (up to
// 20 s): that phone has not, and it is there to set Wi-Fi up, so nothing goes out and the link is left alone. Bluetooth
// and a TLS connection together do not fit in internal RAM (11-07: 32,003 bytes after Wi-Fi was set up over the link).
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "yaykit_link.h"
#include "yaykit_wifi.h"
#include "yk_http.h"

static int checks, failures;
#define CHECK(c)                                                    \
    do {                                                            \
        checks++;                                                   \
        if (!(c)) {                                                 \
            failures++;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
        }                                                           \
    } while (0)

static bool s_ble, s_ble_comes, s_wifi;
static int s_stops, s_waits;
static uint32_t s_waited_ms;

bool yk_link_ble_active(void) { return s_ble; }
esp_err_t yk_link_ble_stop(void) {
    s_ble = false;
    s_stops++;
    return ESP_OK;
}
bool yk_wifi_wait_connected(uint32_t timeout_ms) {
    s_waits++;
    s_waited_ms = timeout_ms;
    if (s_ble_comes) s_ble = true;  // the phone link's start, in another task, while this one waits
    return s_wifi;
}

// The client itself: NULL (nothing reaches it) unless s_fake, then one of F[] as the kept-connection tests set it.
static int s_rx, s_tx;
static bool s_fake;
typedef struct {
    bool open_fails, headers_fail, persistent, closed;
    int write_fails_after;  // writes that go before one fails; -1 never
    int status, writes, opens, url_sets;
} fake_t;
static fake_t F[4];
static int s_inits, s_cleanups, s_pipe[2];
static fake_t *fake(esp_http_client_handle_t client) { return (fake_t *)client; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config) {
    s_rx = config->buffer_size, s_tx = config->buffer_size_tx;
    if (!s_fake || s_inits >= 4) return NULL;
    return (esp_http_client_handle_t)&F[s_inits++];
}
esp_err_t esp_http_client_open(esp_http_client_handle_t client, int len) {
    (void)len;
    if (!client) return ESP_FAIL;
    fake(client)->opens++;
    return fake(client)->open_fails ? ESP_FAIL : ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t client, const char *b, int len) {
    (void)b;
    if (!client) return -1;
    fake_t *f = fake(client);
    if (f->write_fails_after >= 0 && f->writes >= f->write_fails_after) return -1;
    f->writes++;
    return len;
}
int esp_http_client_fetch_headers(esp_http_client_handle_t client) {
    return client && !fake(client)->headers_fail ? 0 : -1;
}
int64_t esp_timer_get_time(void) { static int64_t t; return t += 1000; }  // 1 ms a call (YK_HTTP up, the kept one's age)
int esp_http_client_get_status_code(esp_http_client_handle_t client) { return client ? fake(client)->status : 0; }
int esp_http_client_read(esp_http_client_handle_t client, char *b, int len) { (void)client, (void)b, (void)len; return 0; }
esp_err_t esp_http_client_close(esp_http_client_handle_t client) { (void)client; return ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client) {
    if (client) s_cleanups++;
    return ESP_OK;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *k, const char *v) { (void)client, (void)k, (void)v; return ESP_OK; }
esp_err_t esp_http_client_set_url(esp_http_client_handle_t client, const char *u) {
    (void)u;
    fake(client)->url_sets++;
    return ESP_OK;
}
esp_err_t esp_http_client_set_method(esp_http_client_handle_t client, esp_http_client_method_t m) { (void)client, (void)m; return ESP_OK; }
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t client, int ms) { (void)client, (void)ms; return ESP_OK; }
// A kept connection's socket: a pipe's reading end, readable (a close or an alert while idle) once something is in it
int esp_http_client_get_socket(esp_http_client_handle_t client) { return client && !fake(client)->closed ? s_pipe[0] : -1; }
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client) { (void)client; return true; }
bool esp_http_client_is_persistent_connection(esp_http_client_handle_t client) { return fake(client)->persistent; }
esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }
const char *esp_err_to_name(esp_err_t err) { return err == ESP_OK ? "ESP_OK" : "ERR"; }

/** Fresh fakes: each persistent, answering 200, every write going through. */
static void fakes(void) {
    memset(F, 0, sizeof(F));
    for (int i = 0; i < 4; i++) F[i].persistent = true, F[i].status = 200, F[i].write_fails_after = -1;
    s_inits = s_cleanups = 0;
    s_ble = false;
}
static const uint8_t WAV[20000];  // 5 writes of 4 KB: an upload (16 KB and more: YK_HTTP up)

/** Kept-connection tests (开发包 1.16, yk_cloud_asr_warm): the connection made ahead is the one the upload goes on, a new
 *  one when it is gone, the body again only when it did not all go out, closed after the answer either way. */
static void kept_tests(void) {
    yk_http_kept_t kept = {0};
    yk_http_response_t res;
    s_fake = true;
    CHECK(pipe(s_pipe) == 0);

    // Nothing kept: a new connection, closed after
    fakes();
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr?language=zh", "t", "audio/wav", WAV, sizeof(WAV),
                            30000, 0, &res) == ESP_OK && res.status == 200);
    CHECK(s_inits == 1 && s_cleanups == 1 && !kept.client && F[0].writes == 5);
    yk_http_free(&res);

    // Warm, then the upload on that same connection (no second TLS), closed after
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK);
    yk_http_free(&res);
#if CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
    CHECK(kept.client == (esp_http_client_handle_t)&F[0] && s_cleanups == 0);
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_OK);
    CHECK(s_inits == 1 && F[0].opens == 2 && F[0].url_sets == 1 && F[0].writes == 5 && s_cleanups == 1 && !kept.client);
    yk_http_free(&res);

    // The server asked to close after /me: not kept
    fakes();
    F[0].persistent = false;
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && !kept.client && s_cleanups == 1);
    yk_http_free(&res);

    // Kept, gone before the body was all out: all of it again on a new one
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    F[0].write_fails_after = 2;
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_OK);
    CHECK(s_inits == 2 && F[1].writes == 5 && s_cleanups == 2 && !kept.client);
    yk_http_free(&res);

    // Kept, all of it out, no answer: never again (the service may have it, and it is paid for)
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    F[0].headers_fail = true;
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_FAIL);
    CHECK(s_inits == 1 && s_cleanups == 1);
    yk_http_free(&res);

    // A new one failing before all went: not again either (yk_send_again: only a kept one's)
    fakes();
    F[0].write_fails_after = 1;
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_FAIL && s_inits == 1);
    yk_http_free(&res);

    // Readable while idle (closed by the other side): not sent on, a new one
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    CHECK(write(s_pipe[1], "x", 1) == 1);
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_OK);
    CHECK(s_inits == 2 && F[0].opens == 1 && F[1].writes == 5 && s_cleanups == 2);
    yk_http_free(&res);
    char drain;
    CHECK(read(s_pipe[0], &drain, 1) == 1);

    // Bluetooth came on meanwhile: not sent on (the two do not fit in internal RAM)
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    s_ble = true;
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_OK && s_inits == 2 && F[0].opens == 1);
    yk_http_free(&res);
    s_ble = false;

    // Older than YK_HTTP_KEEP_MS: a new one
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    kept.since_ms -= YK_HTTP_KEEP_MS;
    CHECK(yk_http_send_kept(&kept, HTTP_METHOD_POST, "/device/v1/asr", "t", "audio/wav", WAV, sizeof(WAV), 30000, 0,
                            &res) == ESP_OK && s_inits == 2 && F[0].opens == 1);
    yk_http_free(&res);

    // Let go of (cool): closed, nothing sent
    fakes();
    CHECK(yk_http_kept_warm(&kept, "/device/v1/me", "t", &res) == ESP_OK && kept.client);
    yk_http_free(&res);
    yk_http_kept_drop(&kept);
    CHECK(!kept.client && s_cleanups == 1 && F[0].writes == 0);
    yk_http_kept_drop(&kept);
    CHECK(s_cleanups == 1);
#else
    // TLS's buffers in internal RAM: nothing kept, the /me all it does
    CHECK(!kept.client && s_cleanups == 1);
#endif

    // A log line's path: /device/v1/<kind>, never a key or a query (F-03)
    CHECK(yk_http_path_kind_len("/device/v1/asr?language=zh") == 14);
    CHECK(yk_http_path_kind_len("/device/v1/data/notes/my secret") == 15);
    CHECK(yk_http_path_kind_len("/device/v1/me") == 13);
    CHECK(yk_http_path_kind_len("/x") == 2);
    s_fake = false;
}

static esp_err_t prepare(bool ble, bool ble_comes, bool wifi, const char **code) {
    s_ble = ble, s_ble_comes = ble_comes, s_wifi = wifi;
    s_stops = s_waits = 0;
    s_waited_ms = 0;
    *code = NULL;
    return yk_http_prepare(code);
}

int main(void) {
    const char *code;
    // Nothing in the way
    CHECK(prepare(false, false, true, &code) == ESP_OK && !code && s_stops == 0 && s_waits == 1 && s_waited_ms == 20000);
    // Bluetooth on as it comes: stopped, then Wi-Fi, then it goes
    CHECK(prepare(true, false, true, &code) == ESP_OK && !code && s_stops == 1 && !s_ble);
    // No Wi-Fi in its time
    CHECK(prepare(false, false, false, &code) == ESP_ERR_TIMEOUT && !strcmp(code, "NO_WIFI") && s_stops == 0);
    // Bluetooth on during the wait, and Wi-Fi came (the phone set it up): not sent, the link left alone
    CHECK(prepare(false, true, true, &code) == ESP_ERR_INVALID_STATE && !strcmp(code, "LINK"));
    CHECK(s_stops == 0 && s_ble && s_waits == 1);
    // The same, and no Wi-Fi: what it was before, the link left alone as well
    CHECK(prepare(false, true, false, &code) == ESP_ERR_TIMEOUT && !strcmp(code, "NO_WIFI") && s_stops == 0 && s_ble);
    // Bluetooth stopped and on again during the wait: this phone is another turn
    CHECK(prepare(true, true, true, &code) == ESP_ERR_INVALID_STATE && !strcmp(code, "LINK") && s_stops == 1 && s_ble);
    // Callers that do not ask why
    s_ble = false, s_ble_comes = true, s_wifi = true;
    CHECK(yk_http_prepare(NULL) == ESP_ERR_INVALID_STATE);
    s_ble = false, s_ble_comes = false, s_wifi = false;
    CHECK(yk_http_prepare(NULL) == ESP_ERR_TIMEOUT);

    // The client's buffers: as written, or the firmware's smallest (above its malloc limit they are in PSRAM)
    CHECK(!yk_http_client("/device/v1/status", HTTP_METHOD_POST, NULL, NULL, 1000));
#if CONFIG_YK_CLOUD_HTTP_BUFFER_MIN
    CHECK(s_rx == CONFIG_YK_CLOUD_HTTP_BUFFER_MIN && s_tx == CONFIG_YK_CLOUD_HTTP_BUFFER_MIN);
#else
    CHECK(s_rx == 2048 && s_tx == 1536);
#endif

    kept_tests();
    printf("yaykit_cloud http host tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
