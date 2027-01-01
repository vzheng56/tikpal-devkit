/*
 * Audio hardware: one I2S port (I2S0) shared by
 *   - ES8311 DAC -> amplifier -> speaker      (transmit, standard I2S, stereo)
 *   - ES7210 4-channel ADC <- 4 microphones   (receive, 4-slot TDM)
 * Both directions use the same MCLK/BCLK/WS pins and the same sample rate. The speaker's codec device opens and
 * closes on top of that; the microphones are set up once (audio_mic_setup) and then only listen or not.
 * The rate is chosen once, at start: 24 kHz (the default) or 16 kHz (speech).
 * Open the codec devices at audio_sample_rate().
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "audio_codec_ctrl_if.h"
#include "esp_codec_dev.h"
#include "esp_err.h"

#define AUDIO_SAMPLE_RATE 24000 /* the default rate; audio_init_rate() picks another */
#define AUDIO_MIC_SLOTS   4

/* Same as audio_init_rate(AUDIO_SAMPLE_RATE): ESP_OK if audio runs at 24 kHz, ESP_ERR_INVALID_STATE if it
 * already runs at another rate. */
esp_err_t audio_init(void);

/* Starts audio at 16000 or 24000 Hz. ESP_ERR_INVALID_STATE if it already runs at another rate. */
esp_err_t audio_init_rate(uint32_t sample_rate);

/* The I2S DMA buffer (P13): how far the speaker runs behind what is written to it. One buffer serves both
 * directions (they share a port and must be created together), so a shallow one also leaves the microphones less
 * slack against a busy CPU. Default 8 frames of 20 ms (160 ms): what yaykit_audio's capture was measured with.
 * Party Play's low-latency sound uses 4 x 5 ms, Breathe 12 x 5 ms (60 ms). */
typedef struct {
    uint32_t sample_rate;  /* 16000 or 24000 */
    uint8_t  frame_ms;     /* one DMA frame: 5, 10 or 20 (0 = 20) */
    uint8_t  frames;       /* DMA frames: 2..16 (0 = 8) */
} audio_config_t;
/* Starts audio with these settings. When audio already runs: ESP_ERR_INVALID_STATE for another rate; another DMA
 * size is kept as it is (logged), so read audio_dma_frame_samples() / audio_dma_frames() rather than assume. */
esp_err_t audio_init_cfg(const audio_config_t *cfg);
/* Samples (per channel) in one DMA frame, and the number of frames; 0 until audio started. */
uint32_t audio_dma_frame_samples(void);
uint32_t audio_dma_frames(void);

/* The running rate, 0 until audio started. */
uint32_t audio_sample_rate(void);

/* NULL until audio_init() succeeded. */
esp_codec_dev_handle_t audio_speaker(void);
esp_codec_dev_handle_t audio_mic(void);

/* Control interface of the ES8311 (for register-level diagnostics). */
const audio_codec_ctrl_if_t *audio_speaker_ctrl(void);

/* ---- The microphones, set up once (2026-11-24, docs/delivery/2026-11-24-开机开麦慢-排查.md) ----
 * Opening them with esp_codec_dev_open() wrote some 50 ES7210 registers over the shared I2C bus, and closing them
 * powered the ADC down again: right after boot, while a TLS handshake held the CPU, that open took up to 1.5 s.
 * Now the ES7210 is set up once and stays powered (its microphone bias too, so no pop at each open), and an open is
 * the I2S receive channel alone: nothing is written to the ES7210. Only the gain, when it changes, and the power,
 * when the screen has been off a while, are written, and never at an open unless they are due then.
 * Call these from one task (yaykit_audio's capture task); audio_mic() is the codec device to read from. */

#define AUDIO_MIC_GAIN_DB 30.0f /* the gain set up with: the board's telling gain (yaykit_audio yk_mic_board.h) */

/* Sets the ES7210 up whole (its sample rate and format, powered, AUDIO_MIC_GAIN_DB), not listening. Once; again
 * returns ESP_OK. ESP_ERR_INVALID_STATE before audio_init*() or without an ES7210. The transmit channel is left as
 * audio_init*() made it, in the speaker's format (2 x 16 bits): that open, with the speaker closed, doubles its DMA
 * (8 x 2,560 bytes instead of 8 x 1,280, see yaykit_speak's yk_speak_open_for_mic), and it is put back (2026-11-28). */
esp_err_t audio_mic_setup(void);
/* Listening on or off: the I2S receive channel only (its format, then on; or off). No register written. On with the
 * speaker closed, the transmit channel's DMA doubles as above, until the speaker's next open (yk_speak_mic,
 * yk_speak_reclaim). */
esp_err_t audio_mic_listen(bool on);
bool      audio_mic_listening(void);
/* The ES7210's gain on all four inputs. Written only when it is not the gain already set; while powered off, kept
 * and written at power on. */
esp_err_t audio_mic_set_gain(float db);
float     audio_mic_gain(void);
/* The ES7210's power: off is its analog part, microphone bias and clocks down (esp_codec_dev's es7210 stop, 9
 * registers; the datasheet's 10 uA), on is its start again (some 25) and the gain. Not off while listening. */
esp_err_t audio_mic_power(bool on);
bool      audio_mic_powered(void);
/* The whole set-up again, from the ES7210's reset (its registers, then powered, the gain kept): the way back when
 * listening reads nothing. Listening as before. */
esp_err_t audio_mic_reset(void);
/* Register writes since the start: gain writes, power ons and offs, resets (for the console and the tests). */
typedef struct {
    uint32_t gain_writes, power_ons, power_offs, resets;
} audio_mic_counts_t;
void audio_mic_counts(audio_mic_counts_t *out);
