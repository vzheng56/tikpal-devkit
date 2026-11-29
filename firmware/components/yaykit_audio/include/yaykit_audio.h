// The shared audio front end, device side (docs/architecture/audio.md, docs/design/yay-device.md 6.6): one
// capture task reads the ES7210's 4-slot TDM at 16 kHz, combines the two microphone pairs (yk_fe), runs ESP-SR's
// nsnet2 noise suppression and vadnet voice activity, then gain and limiter, and hands 16 kHz mono PCM to the
// firmware. On the 2026-11 board (r1b, yk_mic_board.h) each open's first 100 ms are dropped before all of that,
// and the front end picks the signal up from there with a 10 ms fade-in: frames start 0.1 s later there. The models
// live in the `models` partition above 16 MB (not mappable), so they are read into PSRAM at start. A ring keeps what
// was captured since yk_audio_start(), up to 0.5 s, for the first word.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "yk_fe.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YK_AUDIO_RATE        16000
#define YK_AUDIO_PREROLL_MS  500

/** Processed audio, 16 kHz mono, in chunks of the noise model's size (16 ms for nsnet2). From the capture task. */
typedef void (*yk_audio_frame_fn)(const int16_t *pcm, size_t samples, bool speech, uint8_t level, void *ctx);

typedef struct {
    yk_audio_mode_t mode;       // YK_AUDIO_PUSH_TO_TALK for talking to Yay
    bool noise_suppression;     // nsnet2; off = the combined microphones as they are
    bool voice_activity;        // vadnet; off = the front end's energy gate
    float mic_gain_db;          // ES7210 gain; 0 = the board's own (r1 30 dB, r1b 27 dB; yk_mic_board.h)
    yk_audio_frame_fn on_frame;
    void *ctx;
    // Yay 0.3 (转写做精 ⑥: the service's fe.agc false): no automatic gain; every sample times YK_AUDIO_FIXED_GAIN_DB,
    // then the limiter with a slow release (YK_AUDIO_FIXED_RELEASE_MS). false (as every app before it): the automatic
    // gain, nothing changes.
    bool fixed_gain;
} yk_audio_config_t;

/** The fixed gain and the limiter's release with yk_audio_config_t.fixed_gain (一号机's 收音层, 成绩 §12: +12 dB, 800 ms;
 *  device.ts frontEnd: "+12 dB in 0.3"). */
#define YK_AUDIO_FIXED_GAIN_DB     12.0f
#define YK_AUDIO_FIXED_RELEASE_MS  800.0f

/** Starts the board's audio at 16 kHz, loads the models into PSRAM, creates the capture task (idle). */
esp_err_t yk_audio_init(void);

/** Opens the microphones; frames start arriving. ESP_ERR_INVALID_STATE while running. */
esp_err_t yk_audio_start(const yk_audio_config_t *cfg);
/** Closes the microphones once the frame in progress is done. Returns when they are closed. */
void yk_audio_stop(void);
bool yk_audio_running(void);

/** The microphones' open is tried again after a failure, YK_AUDIO_OPEN_TRIES in all, YK_AUDIO_OPEN_RETRY_MS apart (0.1.20:
 *  a flash erase or write disables the cache and can hold the ES7210's I2C read past its timeout). */
#define YK_AUDIO_OPEN_TRIES    3
#define YK_AUDIO_OPEN_RETRY_MS 20

/** 0.3 (11-24, docs/delivery/2026-11-24-开机开麦慢-排查.md): the ES7210 is set up once at yk_audio_init() and stays
 *  powered; an open is the I2S receive channel alone, no register written (it was some 50 over the shared I2C bus,
 *  and a TLS handshake made that open take up to 1.5 s). The rest of it (yk_mic_keep.h):
 *  - between opens the capture task writes the gain the next open wants, and powers the ES7210 down once the screen
 *    has been off, or resting (yk_audio_screen_idle), YK_AUDIO_MIC_OFF_AFTER_S (about 63 mW running, datasheet;
 *    10 uA down), up again as it lights or wakes;
 *  - an open whose reads are flat YK_AUDIO_MIC_FLAT_MS (nothing, not even the microphones' noise), or fail, sets
 *    the ES7210 up again whole, once (`YK_AUDIO mic reset why=`). */
#define YK_AUDIO_MIC_OFF_AFTER_S 60
#define YK_AUDIO_MIC_FLAT_MS     300
/** What an open had to write to the ES7210 after all (yk_audio_stats_t open_wrote): its power (the screen lit by
 *  the key itself after a long while off), the gain (an app's own), the whole set-up again. */
#define YK_AUDIO_OPEN_WROTE_POWER 1
#define YK_AUDIO_OPEN_WROTE_GAIN  2
#define YK_AUDIO_OPEN_WROTE_RESET 4

/** A hint from the app: the screen is lit but resting (true), a screensaver or a dimmed face, or in use again
 *  (false). Resting counts as off for the ES7210's power: YK_AUDIO_MIC_OFF_AFTER_S from when it rested or went off,
 *  whichever came first (a screensaver or dimmed face lasts up to 30 min, the ES7210 about 17–19 mA on the battery).
 *  An app that never calls it goes by the screen's sleep alone (board_display_asleep). Any task, any time. */
void yk_audio_screen_idle(bool idle);
/** The last yk_audio_start()'s microphones never opened (every try failed): nothing was captured, and nothing will be
 *  until the next start. False before the open has given up, and from the next yk_audio_start(). For whoever started
 *  them: what this press would have said is nothing (Yay: not sent, 没听清; 极简模式: 没录上). */
bool yk_audio_open_failed(void);

/** What was captured since yk_audio_start(), at most the last 0.5 s, oldest first. Returns the samples copied. */
size_t yk_audio_preroll(int16_t *out, size_t max_samples);

/** Level of the last chunk, 0..100. */
uint8_t yk_audio_level(void);

typedef struct {
    bool models;              // nsnet2 and vadnet are available
    uint32_t models_bytes, models_load_ms;
    uint32_t ns_chunk, vad_chunk;  // samples per model call
    uint32_t frames;          // 20 ms reads since start
    uint32_t late;            // reads that took over 40 ms (the I2S buffer is 160 ms deep)
    uint32_t fe_us, ns_us, vad_us, finish_us;  // average per 20 ms of audio
    uint32_t busy_max_us;     // the longest 20 ms worth of processing
    uint32_t open_ms;         // opening the microphones in the last start
    // 0.1.20: the open is tried again after a failure (YK_AUDIO_OPEN_TRIES)
    uint8_t open_tries;       // in the last start: 1 as ever; 0 not tried yet (or the key went up before)
    bool open_failed;         // the last start's open gave up (yk_audio_open_failed)
    uint32_t open_retried;    // since the start of the firmware: opens that took more than one try
    uint32_t open_gave_up;    // ... and that never opened
    // 0.3, the 2026-11 board (yk_mic_board.h): which board this is (told on the first long enough open of a boot;
    // 0 unknown, 1 r1, 2 r1b) and slot3's level that told it; reads dropped at this open's start (r1b, and before the
    // board is known: 5); samples at full scale on each raw slot since the open, the dropped start not counted
    uint8_t mic_board;
    float mic_board_dbfs;
    uint32_t dropped;
    uint32_t full_scale[4];
    // 0.3 (11-24), the ES7210 set up once: what the last open wrote to it after all (YK_AUDIO_OPEN_WROTE_*, 0 as it
    // should be); how long its first reads were flat (the ES7210 taking up its clock again); since the firmware
    // started, the set-ups again; whether it is powered now
    uint8_t open_wrote;
    uint16_t open_flat_ms;
    uint32_t mic_resets;
    bool mic_powered;
} yk_audio_stats_t;
void yk_audio_stats(yk_audio_stats_t *out);

/** `audio stat | rec <ms> [raw|plain|nsonly] | opus <complexity> [bitrate]`: recordings are printed with
 *  yk_audio_print_wav() (tools/yay_dev.py rec). */
esp_err_t yk_audio_register_console(void);

/** Prints PCM as a WAV file: AUDIO_WAV_BEGIN, numbered base64 lines "AW <seq> <data>", AUDIO_WAV_END. */
void yk_audio_print_wav(const int16_t *pcm, size_t samples, int channels, uint32_t rate);

// ---------------------------------------------------------------- push-to-talk recording (P2)
// One utterance kept whole in PSRAM as a WAV, for one-shot recognition (/asr): what yaykit_voice did at 24 kHz
// without noise suppression, here at 16 kHz through the front end. New apps record with this (or stream with
// on_frame); yaykit_voice stays only for Homework Buddy until it moves over. Keep the start cue out of the recording
// as the main firmware does: yk_speak_chime(YK_CHIME_START) returns once heard, then yk_audio_rec_start().

/** Reserves the buffer for max_seconds (32 KB a second) and starts the board's audio at 16 kHz (yk_audio_init()). */
esp_err_t yk_audio_rec_init(int max_seconds);
/** Opens the microphones (push-to-talk settings, noise suppression and voice activity on) and records from the
 *  first frame, preroll included; stops by itself at the maximum. ESP_ERR_INVALID_STATE while the microphones
 *  are open for something else. */
esp_err_t yk_audio_rec_start(void);
/** Stops; returns once the microphones are closed. */
void yk_audio_rec_stop(void);
bool yk_audio_rec_running(void);
/** The last recording as a WAV (16 kHz mono 16-bit), valid until the next start. speech: the voice activity heard
 *  speech in it (when not, an app need not send it: no points for silence). NULL when nothing was recorded. */
const uint8_t *yk_audio_rec_wav(size_t *len, float *seconds, bool *speech);

// ---------------------------------------------------------------- Opus (60 ms, 16 kHz mono)

typedef struct yk_opus_enc yk_opus_enc_t;
typedef void (*yk_opus_packet_fn)(const uint8_t *packet, size_t bytes, void *ctx);

/** complexity 0..10 (the design uses 1), bitrate in bit/s (0 = 16000), VBR, VOIP. */
yk_opus_enc_t *yk_opus_enc_create(int complexity, int bitrate);
/** Buffers samples and emits one packet per 960 samples. Returns the packets emitted, or -1 on an encoder error. */
int yk_opus_enc_feed(yk_opus_enc_t *enc, const int16_t *pcm, size_t samples, yk_opus_packet_fn on_packet, void *ctx);
/** Drops buffered samples (between turns). */
void yk_opus_enc_reset(yk_opus_enc_t *enc);
/** The bitrate from the next packet on, bit/s (0 = 16000), as yk_opus_enc_create's: Yay 0.3's talk turns at the
 *  service's fe.kbps. 0, or an esp_audio_err_t. */
int yk_opus_enc_set_bitrate(yk_opus_enc_t *enc, int bitrate);
/** Microseconds the last packet took to encode; bytes of all packets so far. */
uint32_t yk_opus_enc_last_us(const yk_opus_enc_t *enc);
size_t yk_opus_enc_bytes(const yk_opus_enc_t *enc);
void yk_opus_enc_destroy(yk_opus_enc_t *enc);

#ifdef __cplusplus
}
#endif
