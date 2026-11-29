#include "yaykit_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "board.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_nsn_models.h"
#include "sdkconfig.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_vadn_models.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "model_path.h"
#include "yk_mic_board.h"
#include "yk_mic_keep.h"
#include "yk_ptt.h"
#include "yk_retry.h"
#include "yk_srmodels.h"

static const char *TAG = "yk_audio";
extern const esp_nsn_iface_t esp_nsnet2_quantized;  // libnsnet.a

#define I2S_RATE    YK_AUDIO_RATE    // the port runs at 16 kHz: no resampling (P0 6)
#define FRAME       (I2S_RATE / 50)  // 20 ms: one I2S read
#define SLOTS       4
#define FIFO_MAX    2048  // samples between the stages (model chunks are at most 512)
#define CHUNK_MAX   1024  // largest model chunk accepted
#define PREROLL     (YK_AUDIO_RATE * YK_AUDIO_PREROLL_MS / 1000)
#define TASK_CORE   1
#define TASK_PRIO   7     // under playback (8) and the side key (12), over LVGL (6)
#define IDLE_LOOK_MS 250  // between opens the capture task looks at the screen this often (the ES7210's power)

typedef struct {
    int16_t d[FIFO_MAX];
    size_t n;
} fifo_t;

static struct {
    bool inited, models;
    TaskHandle_t task;
    SemaphoreHandle_t stopped;
    volatile bool run, running;
    volatile bool open_failed;  // the last start's open gave up (yk_audio_open_failed)
    uint32_t open_retried, open_gave_up;  // since the firmware started (yk_audio_stats)
    // The microphone board (yk_mic_board.h): told once a boot, kept in memory only. `id` is PSRAM; without it the
    // board is taken as r1 (yk_audio_init).
    volatile yk_mic_board_t board;
    float board_dbfs;
    yk_mic_board_id_t *id;
#if CONFIG_YAY_DEV
    float gain_override;  // `audio gain <dB>`: the default gain instead of the board's (0 = the board's)
    volatile uint8_t mic_hold;  // `audio mic on|off|auto`: the ES7210's power held on (1) or off (2) between opens
#endif
    // The ES7210 set up once (yk_mic_keep.h): since when the screen is off (-1 lit), resets since the start, one asked
    // for from the console
    int64_t asleep_since_ms;
    uint32_t mic_resets;
    volatile bool reset_asked;
    volatile bool screen_idle;  // yk_audio_screen_idle: lit but resting (a screensaver, a dimmed face)
    yk_audio_config_t cfg;
    yk_fe_t *fe;
    int16_t *tdm;               // one 20 ms read, PSRAM
    fifo_t *ns_in, *vad_in;     // PSRAM
    // Working buffers in PSRAM: internal RAM is what Wi-Fi, TLS and the models' own state need.
    float *fbuf;                                        // CHUNK_MAX
    int16_t *chunk, *ns_buf, *vad_buf, *combined;       // CHUNK_MAX, CHUNK_MAX, CHUNK_MAX, FRAME
    // nsnet2 and vadnet
    void *models_buf;
    const esp_nsn_iface_t *ns;
    esp_nsn_data_t *ns_data;
    const esp_vadn_iface_t *vad;
    model_iface_data_t *vad_data;
    int ns_chunk, vad_chunk;
    bool speech;
    volatile uint8_t level;
    // preroll ring: processed audio since start
    int16_t *ring;
    size_t ring_at, ring_n;
    portMUX_TYPE lock;
    // stats (accumulated in us over `frames`)
    yk_audio_stats_t st;
    uint64_t fe_sum, ns_sum, vad_sum, fin_sum;
    // recording for the console
    int16_t *rec;
    size_t rec_cap, rec_n;
    bool rec_raw;
} A = {.lock = portMUX_INITIALIZER_UNLOCKED};

// ---------------------------------------------------------------- models

/** Reads srmodels.bin from the models partition into PSRAM and registers it with ESP-SR. */
static esp_err_t load_models(void) {
    const int64_t t0 = esp_timer_get_time();
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "models");
    if (!p) return ESP_ERR_NOT_FOUND;
    uint8_t *head = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    if (!head) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_partition_read(p, 0, head, 4096);
    const size_t size = err == ESP_OK ? yk_srmodels_size(head, 4096, p->size) : 0;
    heap_caps_free(head);
    if (!size) {
        ESP_LOGW(TAG, "no speech models in the models partition (write srmodels.bin there)");
        return ESP_ERR_NOT_FOUND;
    }
    A.models_buf = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (!A.models_buf) return ESP_ERR_NO_MEM;
    // In 4 KB pieces: reading into PSRAM goes through an internal bounce buffer as big as the piece (up to 16 KB).
    for (size_t off = 0; off < size && err == ESP_OK; off += 4096)
        err = esp_partition_read(p, off, (uint8_t *)A.models_buf + off, size - off < 4096 ? size - off : 4096);
    if (err != ESP_OK) return err;
    srmodel_list_t *models = srmodel_load(A.models_buf);
    char *ns_name = esp_srmodel_filter(models, ESP_NSNET_PREFIX, NULL);
    char *vad_name = esp_srmodel_filter(models, ESP_VADN_PREFIX, NULL);
    if (!ns_name || !vad_name) {
        ESP_LOGW(TAG, "models partition lacks nsnet or vadnet");
        return ESP_ERR_NOT_FOUND;
    }
    // nsnet2's interface directly: calling esp_nsnet_handle_from_name() would link nsnet3 too, 19 KB of internal
    // .bss. Other noise models need a line here.
    A.ns = strncmp(ns_name, "nsnet2", 6) == 0 ? &esp_nsnet2_quantized : NULL;
    A.vad = esp_vadn_handle_from_name(vad_name);
    if (!A.ns || !A.vad) return ESP_ERR_NOT_FOUND;
    // The models' state goes to PSRAM too: malloc() of any size goes there while they are created.
    heap_caps_malloc_extmem_enable(32);
    const size_t before_ns = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    A.ns_data = A.ns->create(ns_name);
    const size_t before_vad = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    // Push-to-talk turns are short: speech counts after 64 ms, silence after 300 ms.
    A.vad_data = A.vad->create(vad_name, VAD_MODE_1, 1, 64, 300);
    const size_t after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    ESP_LOGI(TAG, "internal RAM: nsnet %d bytes, vadnet %d bytes", (int)(before_ns - before_vad), (int)(before_vad - after));
    if (!A.ns_data || !A.vad_data) return ESP_ERR_NO_MEM;
    A.ns_chunk = A.ns->get_samp_chunksize(A.ns_data);
    A.vad_chunk = A.vad->get_samp_chunksize(A.vad_data);
    A.st.models_bytes = size;
    A.st.models_load_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    A.st.ns_chunk = A.ns_chunk;
    A.st.vad_chunk = A.vad_chunk;
    ESP_LOGI(TAG, "%s + %s: %u bytes in %u ms, chunks %d / %d", ns_name, vad_name, (unsigned)size,
             (unsigned)A.st.models_load_ms, A.ns_chunk, A.vad_chunk);
    return A.ns_chunk > 0 && A.vad_chunk > 0 && A.ns_chunk <= CHUNK_MAX && A.vad_chunk <= CHUNK_MAX ? ESP_OK : ESP_FAIL;
}

// ---------------------------------------------------------------- capture

static void push(fifo_t *f, const int16_t *x, size_t n) {
    if (f->n + n > FIFO_MAX) n = FIFO_MAX - f->n;  // cannot happen with chunks <= 1024; never overrun
    memcpy(f->d + f->n, x, n * sizeof(int16_t));
    f->n += n;
}

static void take(fifo_t *f, int16_t *out, size_t n) {
    memcpy(out, f->d, n * sizeof(int16_t));
    memmove(f->d, f->d + n, (f->n - n) * sizeof(int16_t));
    f->n -= n;
}

static void ring_write(const int16_t *x, size_t n) {
    taskENTER_CRITICAL(&A.lock);
    for (size_t i = 0; i < n; i++) {
        A.ring[A.ring_at] = x[i];
        A.ring_at = (A.ring_at + 1) % PREROLL;
    }
    A.ring_n = A.ring_n + n > PREROLL ? PREROLL : A.ring_n + n;
    taskEXIT_CRITICAL(&A.lock);
}

static void record(const int16_t *x, size_t n) {
    if (!A.rec) return;
    if (A.rec_n + n > A.rec_cap) n = A.rec_cap - A.rec_n;
    memcpy(A.rec + A.rec_n, x, n * sizeof(int16_t));
    A.rec_n += n;
}

/** Gain, limiter and delivery of one chunk (the voice-activity decision is the latest). */
static void deliver(int16_t *pcm, size_t n) {
    const int64_t t0 = esp_timer_get_time();
    for (size_t i = 0; i < n; i++) A.fbuf[i] = pcm[i] / 32768.0f;
    const int speech = A.cfg.voice_activity && A.models ? (A.speech ? 1 : 0) : -1;
    A.level = yk_fe_finish(A.fe, A.fbuf, n, speech, pcm);
    A.fin_sum += (uint64_t)(esp_timer_get_time() - t0);
    ring_write(pcm, n);
    if (!A.rec_raw) record(pcm, n);
    if (A.cfg.on_frame) A.cfg.on_frame(pcm, n, A.speech, A.level, A.cfg.ctx);
}

static void process_frame(void) {
    int64_t t = esp_timer_get_time();
    const size_t k = yk_fe_capture(A.fe, A.tdm, FRAME, A.fbuf);
    int16_t *combined = A.combined;
    for (size_t i = 0; i < k; i++) {
        float v = A.fbuf[i] * 32768.0f;
        combined[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    int64_t now = esp_timer_get_time();
    A.fe_sum += (uint64_t)(now - t);
    if (!A.cfg.noise_suppression || !A.models) {
        if (A.cfg.voice_activity && A.models) {
            push(A.vad_in, combined, k);
            while (A.vad_in->n >= (size_t)A.vad_chunk) {
                take(A.vad_in, A.chunk, A.vad_chunk);
                t = esp_timer_get_time();
                A.speech = A.vad->detect(A.vad_data, A.chunk) == VAD_SPEECH;
                A.vad_sum += (uint64_t)(esp_timer_get_time() - t);
                deliver(A.chunk, A.vad_chunk);
            }
        } else {
            deliver(combined, k);
        }
        return;
    }
    push(A.ns_in, combined, k);
    while (A.ns_in->n >= (size_t)A.ns_chunk) {
        take(A.ns_in, A.ns_buf, A.ns_chunk);
        t = esp_timer_get_time();
        A.ns->process(A.ns_data, A.ns_buf, A.chunk);
        A.ns_sum += (uint64_t)(esp_timer_get_time() - t);
        if (A.cfg.voice_activity) {
            push(A.vad_in, A.chunk, A.ns_chunk);
            while (A.vad_in->n >= (size_t)A.vad_chunk) {
                take(A.vad_in, A.vad_buf, A.vad_chunk);
                t = esp_timer_get_time();
                A.speech = A.vad->detect(A.vad_data, A.vad_buf) == VAD_SPEECH;
                A.vad_sum += (uint64_t)(esp_timer_get_time() - t);
            }
        }
        deliver(A.chunk, A.ns_chunk);
    }
}

// The microphones' open, tried again after a failure (yk_retry, YK_AUDIO_OPEN_TRIES). The ES7210 is set up already
// (audio_mic_setup at yk_audio_init): an open is the I2S receive channel alone, no register written.
typedef struct {
    int tries;
} open_try_t;

static int open_attempt(void *ctx) {
    open_try_t *o = ctx;
    o->tries++;
    const esp_err_t r = audio_mic_listen(true);
    if (r != ESP_OK) ESP_LOGW(TAG, "microphones did not open (try %d of %d)", o->tries, YK_AUDIO_OPEN_TRIES);
    return r != ESP_OK;
}

/** The gain an open with these settings uses: the app's, or the board's own (in development, `audio gain`'s). */
static float open_gain(const yk_audio_config_t *cfg, yk_mic_board_t board) {
    float gain = cfg->mic_gain_db > 0 ? cfg->mic_gain_db : yk_mic_board_gain_db(board);
#if CONFIG_YAY_DEV
    if (cfg->mic_gain_db <= 0 && A.gain_override > 0) gain = A.gain_override;
#endif
    return gain;
}

/** The ES7210 set up whole again (yk_mic_keep.h): an open that read nothing, or whose reads failed. */
static esp_err_t reset_mic(const char *why) {
    const int64_t t = esp_timer_get_time();
    const esp_err_t err = audio_mic_reset();
    A.mic_resets++;
    printf("YK_AUDIO mic reset why=%s ok=%d ms=%u\n", why, err == ESP_OK, (unsigned)((esp_timer_get_time() - t) / 1000));
    return err;
}

/** The ES7210's power switched, on whichever path (between opens, or an open's own): one line each time, for the field. */
static esp_err_t power_mic(bool on, const char *why) {
    const int64_t t = esp_timer_get_time();
    const esp_err_t err = audio_mic_power(on);
    printf("YK_AUDIO mic power=%s why=%s ok=%d ms=%u\n", on ? "on" : "off", why, err == ESP_OK,
           (unsigned)((esp_timer_get_time() - t) / 1000));
    return err;
}

/** Between opens (the capture task, every IDLE_LOOK_MS and when told): the gain the next open will want written now,
 *  not at it (the r1b's 27 dB after the open that told the board); the ES7210's power by the screen (off once it has
 *  been off or resting YK_AUDIO_MIC_OFF_AFTER_S, on as it lights or wakes). */
static void idle(void) {
    if (A.reset_asked) {
        A.reset_asked = false;
        reset_mic("console");
    }
    audio_mic_set_gain(open_gain(&A.cfg, A.board));  // nothing written when it is set already
    const bool dark = board_display_asleep();
    const bool asleep = dark || A.screen_idle;  // off, or lit and resting: one rest, timed from whichever came first
    const int64_t now = esp_timer_get_time() / 1000;
    if (!asleep) A.asleep_since_ms = -1;
    else if (A.asleep_since_ms < 0) A.asleep_since_ms = now;
    bool want = yk_mic_power_wanted(asleep, asleep ? now - A.asleep_since_ms : 0, YK_AUDIO_MIC_OFF_AFTER_S * 1000LL);
#if CONFIG_YAY_DEV
    if (A.mic_hold) want = A.mic_hold == 1;
#endif
    if (want == audio_mic_powered()) return;
    power_mic(want, dark ? "screen_off" : asleep ? "screen_idle" : "screen_on");
}
/** One read of an open that tells the board (from the capture task). */
static void tell_board(void) {
    const yk_mic_board_t b = yk_mic_board_id_feed(A.id, A.tdm, FRAME, SLOTS);
    if (b == YK_MIC_BOARD_UNKNOWN) return;
    A.board_dbfs = A.id->dbfs;
    A.board = b;
    const int t = (int)lrintf(A.id->dbfs * 10);  // tenths of a dB, printed without the float formatter
    printf("YK_AUDIO board=%s slot3=%s%d.%d\n", yk_mic_board_name(b), t < 0 ? "-" : "", abs(t) / 10, abs(t) % 10);
}

static void open_undo(void *ctx) { (void)ctx, audio_mic_listen(false); }  // what the failed open set up
static void open_pause(void *ctx, int ms) { (void)ctx, vTaskDelay(pdMS_TO_TICKS(ms)); }
static bool open_wanted(void *ctx) { return (void)ctx, A.run; }  // the key went up meanwhile: not wanted any more

static void capture_task(void *arg) {
    (void)arg;
    esp_codec_dev_handle_t mic = audio_mic();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_LOOK_MS));
        if (!A.run) {
            idle();
            continue;
        }
        const int64_t t0 = esp_timer_get_time();
        // This open goes by the board known now (yk_mic_board.h): an r1 as it always did; an r1b, and a board not
        // known yet, without the first 100 ms. The gain is the app's, or the board's own.
        const yk_mic_board_t board = A.board;
        const float gain = open_gain(&A.cfg, board);
        // Written here only when not done between opens: the ES7210 powered down a while after the screen went off
        // (a key that lights the screen and opens at once), an app's own gain.
        uint8_t wrote = 0;
        if (!audio_mic_powered()) {
            power_mic(true, "open");  // the screen woken by this very press, or a hold off (`audio mic off`)
            wrote |= YK_AUDIO_OPEN_WROTE_POWER;
        }
        if (audio_mic_gain() != gain) {
            audio_mic_set_gain(gain);
            wrote |= YK_AUDIO_OPEN_WROTE_GAIN;
        }
        open_try_t ot = {0};
        const yk_retry_t retry = {open_attempt, open_undo, open_pause, open_wanted, &ot};
        bool open = yk_retry(&retry, YK_AUDIO_OPEN_TRIES, YK_AUDIO_OPEN_RETRY_MS, NULL) > 0;
        // The receive channel never came on: the ES7210 set up again whole, once.
        bool reset = false;
        if (!open && A.run) {
            reset = true;
            wrote |= YK_AUDIO_OPEN_WROTE_RESET;
            open = reset_mic("listen") == ESP_OK && audio_mic_listen(true) == ESP_OK;
        }
        // Told at 30 dB only, so the threshold never moves with the gain.
        const bool telling = open && board == YK_MIC_BOARD_UNKNOWN && A.id && gain == YK_MIC_BOARD_ID_GAIN_DB;
        if (telling) yk_mic_board_id_init(A.id, I2S_RATE);
        yk_drop_t drop;
        yk_drop_init(&drop, yk_mic_board_drop_ms(board), I2S_RATE);
        // A dropped start: the front end picks the signal up in the middle (no step from its high-passes, a 10 ms
        // fade-in). An r1 drops nothing and goes as it always did.
        if (open && yk_mic_board_drop_ms(board)) yk_fe_resume(A.fe, YK_MIC_BOARD_FADE_MS);
        A.st.open_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
        A.st.open_tries = (uint8_t)ot.tries;
        if (open && ot.tries > 1) A.open_retried++;
        // Given up only when it was still wanted: the key that went up meanwhile is no failure of the microphones.
        A.st.open_failed = !open && A.run;
        if (A.st.open_failed) {
            A.open_gave_up++;
            ESP_LOGE(TAG, "microphones did not open (%d tries, %u ms)", ot.tries, (unsigned)A.st.open_ms);
        } else if (open && ot.tries > 1) {
            ESP_LOGW(TAG, "microphones opened on try %d (%u ms)", ot.tries, (unsigned)A.st.open_ms);
        }
        A.open_failed = A.st.open_failed;
        A.running = open;
        int64_t last = esp_timer_get_time();
        // Reads with nothing in them, not even the microphones' noise (yk_mic_keep.h): flat that long, or a read that
        // fails, sets the ES7210 up again, once an open.
        yk_mic_flat_t flat;
        yk_mic_flat_init(&flat, 1000 * FRAME / I2S_RATE, YK_AUDIO_MIC_FLAT_MS);
        while (open && A.run) {
            if (esp_codec_dev_read(mic, (uint8_t *)A.tdm, FRAME * SLOTS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
                ESP_LOGW(TAG, "read failed");
                if (reset) break;
                reset = true;
                wrote |= YK_AUDIO_OPEN_WROTE_RESET;
                if (reset_mic("read") == ESP_OK && audio_mic_listen(true) == ESP_OK) continue;
                break;
            }
            const int64_t t = esp_timer_get_time();
            if (t - last > 40000 && A.st.frames) A.st.late++;
            last = t;
            if (A.rec_raw) record(A.tdm, FRAME * SLOTS);  // raw keeps every read, the dropped start too
            const bool is_flat = yk_mic_flat(A.tdm, FRAME, SLOTS);
            if (yk_mic_flat_feed(&flat, is_flat) && !reset) {
                reset = true;
                wrote |= YK_AUDIO_OPEN_WROTE_RESET;
                if (reset_mic("flat") != ESP_OK || audio_mic_listen(true) != ESP_OK) break;
            }
            A.st.open_flat_ms = (uint16_t)(flat.start_ms > 65535 ? 65535 : flat.start_ms);
            // A flat read tells no board: slot3's level is the microphone's or the chip's, never a missing clock's.
            if (telling && A.board == YK_MIC_BOARD_UNKNOWN && !is_flat) tell_board();
            // The dropped start goes nowhere: not into the combiner, noise suppression, voice activity, gain or the
            // preroll, so none of them takes the pop for sound.
            if (yk_drop_take(&drop, FRAME)) {
                A.st.dropped++;
                continue;
            }
            yk_count_full_scale(A.tdm, FRAME, SLOTS, A.st.full_scale);
            process_frame();
            const uint32_t busy = (uint32_t)(esp_timer_get_time() - t);
            if (busy > A.st.busy_max_us) A.st.busy_max_us = busy;
            A.st.frames++;
        }
        audio_mic_listen(false);  // the receive channel off; the ES7210 stays set up and powered
        A.st.open_wrote = wrote;
        A.running = false;
        xSemaphoreGive(A.stopped);
    }
}

// ---------------------------------------------------------------- API

esp_err_t yk_audio_init(void) {
    if (A.inited) return ESP_OK;
    const size_t at_start = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    esp_err_t err = audio_init_rate(I2S_RATE);
    ESP_LOGI(TAG, "internal RAM: board audio %u bytes (lowest so far %u)",
             (unsigned)(at_start - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    if (err != ESP_OK) return err;
    if (!audio_mic()) return ESP_ERR_NOT_FOUND;
    // The ES7210 set up whole, once (audio.h): from here an open is the I2S receive channel alone.
    err = audio_mic_setup();
    if (err != ESP_OK) return err;
    A.asleep_since_ms = -1;
    A.fe = heap_caps_calloc(1, sizeof(yk_fe_t), MALLOC_CAP_SPIRAM);
    A.tdm = heap_caps_malloc(FRAME * SLOTS * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.ns_in = heap_caps_calloc(1, sizeof(fifo_t), MALLOC_CAP_SPIRAM);
    A.vad_in = heap_caps_calloc(1, sizeof(fifo_t), MALLOC_CAP_SPIRAM);
    A.ring = heap_caps_malloc(PREROLL * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.fbuf = heap_caps_malloc(CHUNK_MAX * sizeof(float), MALLOC_CAP_SPIRAM);
    A.chunk = heap_caps_malloc(CHUNK_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.ns_buf = heap_caps_malloc(CHUNK_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.vad_buf = heap_caps_malloc(CHUNK_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.combined = heap_caps_malloc(FRAME * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    A.id = heap_caps_malloc(sizeof(yk_mic_board_id_t), MALLOC_CAP_SPIRAM);
    if (!A.id) {  // nothing to tell the board with: the first boards' way (no drop, 30 dB), not a drop at every open
        A.board = YK_MIC_BOARD_R1;
        ESP_LOGW(TAG, "no memory to tell the microphone board: taken as r1");
    }
    A.stopped = xSemaphoreCreateBinary();
    if (!A.fe || !A.tdm || !A.ns_in || !A.vad_in || !A.ring || !A.stopped || !A.fbuf || !A.chunk || !A.ns_buf ||
        !A.vad_buf || !A.combined)
        return ESP_ERR_NO_MEM;
    A.models = load_models() == ESP_OK;
    ESP_LOGI(TAG, "internal RAM: lowest so far %u after the models",
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    if (!A.models) ESP_LOGW(TAG, "running without noise suppression and voice activity models");
    A.st.models = A.models;
    // 5 KB: it uses about 2.1 KB (nsnet2 and vadnet keep their work buffers on the heap, in PSRAM).
    if (xTaskCreatePinnedToCore(capture_task, "yk_capture", 5120, NULL, TASK_PRIO, &A.task, TASK_CORE) != pdPASS)
        return ESP_ERR_NO_MEM;
    A.inited = true;
    ESP_LOGI(TAG, "internal RAM: %u bytes in all, %u free", (unsigned)(at_start - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

esp_err_t yk_audio_start(const yk_audio_config_t *cfg) {
    if (!A.inited) return ESP_ERR_INVALID_STATE;
    if (A.run) return ESP_ERR_INVALID_STATE;
    A.cfg = *cfg;
    yk_fe_config_t fc;
    yk_fe_config_for(cfg->mode, &fc);
    if (cfg->fixed_gain) {  // Yay 0.3's fe.agc false: the words as loud as they came, peaks caught slowly
        fc.fixed_gain = true;
        fc.fixed_gain_db = YK_AUDIO_FIXED_GAIN_DB;
        fc.limit_release_ms = YK_AUDIO_FIXED_RELEASE_MS;
    }
    yk_fe_init(A.fe, yk_mic_board_mics(A.board), &fc);
    A.ns_in->n = A.vad_in->n = 0;
    A.speech = false;
    if (A.models) A.vad->clean(A.vad_data);
    taskENTER_CRITICAL(&A.lock);
    A.ring_at = A.ring_n = 0;
    taskEXIT_CRITICAL(&A.lock);
    const bool models = A.st.models;
    const uint32_t bytes = A.st.models_bytes, load = A.st.models_load_ms;
    memset(&A.st, 0, sizeof(A.st));
    A.st.models = models, A.st.models_bytes = bytes, A.st.models_load_ms = load;
    A.st.ns_chunk = A.ns_chunk, A.st.vad_chunk = A.vad_chunk;
    A.fe_sum = A.ns_sum = A.vad_sum = A.fin_sum = 0;
    xSemaphoreTake(A.stopped, 0);
    A.open_failed = false;
    A.run = true;
    xTaskNotifyGive(A.task);
    return ESP_OK;
}

void yk_audio_stop(void) {
    if (!A.run) return;
    A.run = false;
    xSemaphoreTake(A.stopped, pdMS_TO_TICKS(500));
}

bool yk_audio_running(void) { return A.running; }

void yk_audio_screen_idle(bool idle) {
    if (A.screen_idle == idle) return;
    A.screen_idle = idle;
    if (A.task) xTaskNotifyGive(A.task);  // awake again: powered within the capture task's next look, not 250 ms later
}

bool yk_audio_open_failed(void) { return A.open_failed; }

size_t yk_audio_preroll(int16_t *out, size_t max_samples) {
    taskENTER_CRITICAL(&A.lock);
    size_t n = A.ring_n < max_samples ? A.ring_n : max_samples;
    size_t from = (A.ring_at + PREROLL - n) % PREROLL;
    for (size_t i = 0; i < n; i++) out[i] = A.ring[(from + i) % PREROLL];
    taskEXIT_CRITICAL(&A.lock);
    return n;
}

uint8_t yk_audio_level(void) { return A.level; }

// ---------------------------------------------------------------- push-to-talk recording (P2)

static struct {
    yk_ptt_t buf;
    uint8_t *mem;
    volatile bool on;
} R;

/** From the capture task: keeps the frame; full, it ends the capture itself (yk_audio_stop() would wait for this
 *  very task). */
static void rec_frame(const int16_t *pcm, size_t n, bool speech, uint8_t level, void *ctx) {
    (void)level, (void)ctx;
    if (!R.on) return;
    if (!yk_ptt_add(&R.buf, pcm, n, speech)) {
        R.on = false;
        A.run = false;
    }
}

esp_err_t yk_audio_rec_init(int max_seconds) {
    if (max_seconds < 1 || max_seconds > 60) return ESP_ERR_INVALID_ARG;
    esp_err_t err = yk_audio_init();
    if (err != ESP_OK) return err;
    const size_t bytes = yk_ptt_bytes(YK_AUDIO_RATE, max_seconds);
    if (R.mem && R.buf.cap * 2 + YK_PTT_HEADER >= bytes) return ESP_OK;
    heap_caps_free(R.mem);
    R.mem = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!R.mem) return ESP_ERR_NO_MEM;
    yk_ptt_init(&R.buf, R.mem, bytes, YK_AUDIO_RATE);
    return ESP_OK;
}

esp_err_t yk_audio_rec_start(void) {
    if (!R.mem || A.run) return ESP_ERR_INVALID_STATE;
    yk_ptt_reset(&R.buf);
    R.on = true;
    const yk_audio_config_t cfg = {.mode = YK_AUDIO_PUSH_TO_TALK, .noise_suppression = true, .voice_activity = true,
                                   .on_frame = rec_frame};
    const esp_err_t err = yk_audio_start(&cfg);
    if (err != ESP_OK) R.on = false;
    return err;
}

void yk_audio_rec_stop(void) {
    R.on = false;
    yk_audio_stop();
}

bool yk_audio_rec_running(void) { return R.on && A.run; }

const uint8_t *yk_audio_rec_wav(size_t *len, float *seconds, bool *speech) {
    if (R.on) yk_audio_rec_stop();
    const size_t n = R.mem ? yk_ptt_finish(&R.buf) : 0;
    if (len) *len = n;
    if (seconds) *seconds = R.mem ? (float)R.buf.n / YK_AUDIO_RATE : 0;
    if (speech) *speech = R.mem && R.buf.speech_frames > 0;
    return n ? R.mem : NULL;
}

void yk_audio_stats(yk_audio_stats_t *out) {
    *out = A.st;
    out->open_retried = A.open_retried;
    out->open_gave_up = A.open_gave_up;
    out->mic_board = (uint8_t)A.board;
    out->mic_board_dbfs = A.board_dbfs;
    out->mic_resets = A.mic_resets;
    out->mic_powered = audio_mic_powered();
    const uint32_t f = A.st.frames ? A.st.frames : 1;
    out->fe_us = (uint32_t)(A.fe_sum / f);
    out->ns_us = (uint32_t)(A.ns_sum / f);
    out->vad_us = (uint32_t)(A.vad_sum / f);
    out->finish_us = (uint32_t)(A.fin_sum / f);
}

// ---------------------------------------------------------------- console

#include "esp_console.h"
#include "mbedtls/base64.h"

void yk_audio_print_wav(const int16_t *pcm, size_t samples, int channels, uint32_t rate) {
    const uint32_t data = (uint32_t)(samples * sizeof(int16_t));
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0};
    h[22] = (uint8_t)channels;
    const uint32_t riff = 36 + data, byte_rate = rate * channels * 2, block = channels * 2;
    memcpy(h + 4, &riff, 4);
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4);
    memcpy(h + 32, &block, 2);
    h[34] = 16;
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
    printf("AUDIO_WAV_BEGIN %u %u %d\n", (unsigned)(44 + data), (unsigned)rate, channels);
    unsigned char line[96];
    size_t len;
    // Each line is "AW <seq> <base64>": a log line from another task can land between them, and the reader keeps
    // only well-formed lines in sequence (an unframed dump shifted the TDM slots wherever a log line got decoded).
    mbedtls_base64_encode(line, sizeof(line), &len, h, 44);
    line[len] = 0;
    printf("AW 0 %s\n", (char *)line);
    const uint8_t *bytes = (const uint8_t *)pcm;
    for (size_t off = 0; off < data; off += 57) {
        const size_t n = data - off < 57 ? data - off : 57;
        mbedtls_base64_encode(line, sizeof(line), &len, bytes + off, n);
        line[len] = 0;
        printf("AW %u %s\n", (unsigned)(off / 57 + 1), (char *)line);
        if ((off / 57) % 128 == 127) vTaskDelay(1);
    }
    puts("AUDIO_WAV_END");
}

static void print_stats(const char *tag) {
    yk_audio_stats_t s;
    yk_audio_stats(&s);
    printf("AUDIO_STAT %s models=%d model_bytes=%u model_load_ms=%u ns_chunk=%u vad_chunk=%u frames=%u late=%u "
           "open_ms=%u open_tries=%u open_failed=%d open_retried=%u open_gave_up=%u fe_us=%u ns_us=%u vad_us=%u finish_us=%u "
           "busy_max_us=%u cpu_pct=%.1f board=%s board_dbfs=%.1f dropped=%u full_scale=%u/%u/%u/%u open_wrote=%u "
           "open_flat_ms=%u mic_resets=%u mic_powered=%d\n",
           tag, s.models, (unsigned)s.models_bytes, (unsigned)s.models_load_ms, (unsigned)s.ns_chunk,
           (unsigned)s.vad_chunk, (unsigned)s.frames, (unsigned)s.late, (unsigned)s.open_ms, (unsigned)s.open_tries,
           s.open_failed, (unsigned)s.open_retried, (unsigned)s.open_gave_up, (unsigned)s.fe_us,
           (unsigned)s.ns_us, (unsigned)s.vad_us, (unsigned)s.finish_us, (unsigned)s.busy_max_us,
           (s.fe_us + s.ns_us + s.vad_us + s.finish_us) / 200.0,  // per 20 ms of audio
           yk_mic_board_name((yk_mic_board_t)s.mic_board), s.mic_board_dbfs, (unsigned)s.dropped,
           (unsigned)s.full_scale[0], (unsigned)s.full_scale[1], (unsigned)s.full_scale[2], (unsigned)s.full_scale[3],
           (unsigned)s.open_wrote, (unsigned)s.open_flat_ms, (unsigned)s.mic_resets, s.mic_powered);
}

#define OPUS_TEST_STACK (32 * 1024)

typedef struct {
    int complexity, bitrate;
    uint32_t packets, bytes, max_us, stack_used;
    uint64_t sum_us;
    SemaphoreHandle_t done;
} opus_job_t;

static void opus_task(void *arg) {
    opus_job_t *job = arg;
    yk_opus_enc_t *enc = yk_opus_enc_create(job->complexity, job->bitrate);
    for (size_t off = 0; enc && off + 960 <= A.rec_n; off += 960) {
        const int got = yk_opus_enc_feed(enc, A.rec + off, 960, NULL, NULL);
        if (got < 0) break;
        const uint32_t us = yk_opus_enc_last_us(enc);
        job->packets += (uint32_t)got;
        job->sum_us += us;
        if (us > job->max_us) job->max_us = us;
    }
    if (enc) job->bytes = (uint32_t)yk_opus_enc_bytes(enc);
    yk_opus_enc_destroy(enc);
    job->stack_used = OPUS_TEST_STACK - uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t);
    xSemaphoreGive(job->done);
    vTaskSuspend(NULL);  // deleted by the console with its PSRAM stack
}

static int audio_cmd(int argc, char **argv) {
    const char *sub = argc > 1 ? argv[1] : "stat";
    if (!strcmp(sub, "stat")) {
        print_stats("now");
        return 0;
    }
#if CONFIG_YAY_DEV
    if (!strcmp(sub, "gain")) {
        // audio gain [<dB>|board]: the ES7210's default gain for the opens that follow (yay firstword, a press, a
        // recording), instead of the board's; `board` goes back to it. For comparing gains on one board.
        if (argc > 2) A.gain_override = !strcmp(argv[2], "board") ? 0 : (float)atof(argv[2]);
        const yk_mic_board_t b = A.board;
        printf("AUDIO_GAIN board=%s board_db=%.1f override=%.1f\n", yk_mic_board_name(b), yk_mic_board_gain_db(b),
               A.gain_override);
        return 0;
    }
    if (!strcmp(sub, "mic")) {
        // audio mic [on|off|auto|reset]: the ES7210 between opens (yk_mic_keep.h). on / off hold its power so (for
        // the standby current with it powered and not; an open still powers it), auto goes back to the screen's rule;
        // reset sets it up whole again. Done by the capture task within IDLE_LOOK_MS; `audio mic` again shows it.
        if (argc > 2) {
            if (!strcmp(argv[2], "reset")) A.reset_asked = true;
            else A.mic_hold = !strcmp(argv[2], "on") ? 1 : !strcmp(argv[2], "off") ? 2 : 0;
            xTaskNotifyGive(A.task);
        }
        audio_mic_counts_t c;
        audio_mic_counts(&c);
        printf("AUDIO_MIC powered=%d listening=%d gain=%.1f hold=%s screen_off=%d screen_idle=%d gain_writes=%u "
               "power_ons=%u power_offs=%u resets=%u\n",
               audio_mic_powered(), audio_mic_listening(), audio_mic_gain(),
               A.mic_hold == 1 ? "on" : A.mic_hold == 2 ? "off" : "auto", board_display_asleep(), A.screen_idle,
               (unsigned)c.gain_writes, (unsigned)c.power_ons, (unsigned)c.power_offs, (unsigned)c.resets);
        return 0;
    }
#endif
    if (!strcmp(sub, "rec") && argc > 2) {
        // audio rec <ms> [raw|plain|nsonly] [mic_gain_db]: raw = the 4 TDM slots; plain = no models; nsonly = no
        // voice model; mic_gain_db (development builds) = the ES7210's gain (default: the board's, r1 30, r1b 27;
        // 0.1 for the lowest, to record the speaker; a gain other than 30 tells no board)
        const int ms = atoi(argv[2]);
        const char *how = argc > 3 ? argv[3] : "";
#if CONFIG_YAY_DEV
        const float gain = argc > 4 ? (float)atof(argv[4]) : 0;
#else
        const float gain = 0;
#endif
        if (ms <= 0 || ms > 10000 || A.run) return 1;
        A.rec_raw = !strcmp(how, "raw");
        A.rec_cap = (size_t)(A.rec_raw ? I2S_RATE : YK_AUDIO_RATE) * ms / 1000 * (A.rec_raw ? SLOTS : 1);
        A.rec = heap_caps_malloc(A.rec_cap * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!A.rec) return 1;
        A.rec_n = 0;
        const yk_audio_config_t cfg = {.mode = YK_AUDIO_PUSH_TO_TALK,
                                       .noise_suppression = strcmp(how, "plain") != 0,
                                       .voice_activity = strcmp(how, "plain") != 0 && strcmp(how, "nsonly") != 0,
                                       .mic_gain_db = gain};
        yk_audio_start(&cfg);
        vTaskDelay(pdMS_TO_TICKS(ms + 100));
        yk_audio_stop();
        print_stats(how[0] ? how : "rec");
        yk_audio_print_wav(A.rec, A.rec_n, A.rec_raw ? SLOTS : 1, A.rec_raw ? I2S_RATE : YK_AUDIO_RATE);
        heap_caps_free(A.rec);
        A.rec = NULL;
        return 0;
    }
    if (!strcmp(sub, "opus") && argc > 2) {
        // audio opus <complexity> [bitrate]: 3 s of capture, then encoded in a task of its own (libopus needs a
        // deep stack); time per 60 ms packet, size, and the stack the encoder used.
        static opus_job_t job;
        job = (opus_job_t){.complexity = atoi(argv[2]), .bitrate = argc > 3 ? atoi(argv[3]) : 16000};
        const uint32_t stack_caps = argc > 4 && !strcmp(argv[4], "internal") ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM;
        A.rec_raw = false;
        A.rec_cap = YK_AUDIO_RATE * 3;
        A.rec = heap_caps_malloc(A.rec_cap * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!A.rec) return 1;
        A.rec_n = 0;
        const yk_audio_config_t cfg = {.mode = YK_AUDIO_PUSH_TO_TALK, .noise_suppression = true, .voice_activity = true};
        yk_audio_start(&cfg);
        vTaskDelay(pdMS_TO_TICKS(3100));
        yk_audio_stop();
        job.done = xSemaphoreCreateBinary();
        TaskHandle_t t;
        if (xTaskCreatePinnedToCoreWithCaps(opus_task, "yk_opus_test", OPUS_TEST_STACK, &job, 5, &t, 0, stack_caps) !=
            pdPASS) {
            heap_caps_free(A.rec);
            A.rec = NULL;
            return 1;
        }
        xSemaphoreTake(job.done, portMAX_DELAY);
        vTaskDeleteWithCaps(t);
        vSemaphoreDelete(job.done);
        printf("AUDIO_OPUS stack=%s complexity=%d packets=%u bytes=%u kbps=%.1f us_avg=%u us_max=%u cpu_pct=%.1f stack_used=%u\n",
               stack_caps == MALLOC_CAP_INTERNAL ? "internal" : "psram", job.complexity, (unsigned)job.packets,
               (unsigned)job.bytes,
               job.packets ? job.bytes * 8.0 / (job.packets * 60.0) : 0.0,
               job.packets ? (unsigned)(job.sum_us / job.packets) : 0, (unsigned)job.max_us,
               job.packets ? job.sum_us / (double)job.packets / 600.0 : 0.0, (unsigned)job.stack_used);
        heap_caps_free(A.rec);
        A.rec = NULL;
        return 0;
    }
#if CONFIG_YAY_DEV
    printf("audio stat | rec <ms> [raw|plain|nsonly] [mic_gain_db] | gain [<dB>|board] | mic [on|off|auto|reset] | "
           "opus <complexity> [bitrate]\n");
#else
    printf("audio stat | rec <ms> [raw|plain|nsonly] | opus <complexity> [bitrate]\n");
#endif
    return 1;
}

esp_err_t yk_audio_register_console(void) {
    const esp_console_cmd_t cmd = {.command = "audio", .help = "audio stat | rec <ms> [raw|plain|nsonly] | opus <c>",
                                   .func = audio_cmd};
    return esp_console_cmd_register(&cmd);
}
