#include "audio.h"

#include "board.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "yk_board_logic.h"

static const char *TAG = "audio";

static esp_codec_dev_handle_t        s_spk;
static esp_codec_dev_handle_t        s_mic;
static const audio_codec_ctrl_if_t *s_spk_ctrl;
static uint32_t                      s_rate; /* 0 until started */
static uint32_t                      s_frame_samples, s_frames;
/* The transmit channel (it also clocks the port) and its DMA in the speaker's format, as started: all its buffers. */
static i2s_chan_handle_t             s_tx;
static uint32_t                      s_tx_dma_bytes;

/* The microphones set up once (audio_mic_setup): the I2S data interface the two codec devices share, the ES7210's
 * own interface and the config it was made with (audio_mic_reset opens it again from that). */
static const audio_codec_data_if_t *s_data_if;
static const audio_codec_if_t      *s_mic_codec;
static es7210_codec_cfg_t           s_mic_cfg;
static esp_codec_dev_sample_info_t  s_mic_fs;
static bool                         s_mic_set_up, s_mic_listening, s_mic_powered;
static float                        s_mic_gain = AUDIO_MIC_GAIN_DB;
static audio_mic_counts_t           s_mic_counts;

esp_err_t audio_init(void)
{
    return audio_init_rate(AUDIO_SAMPLE_RATE);
}

uint32_t audio_sample_rate(void)
{
    return s_rate;
}

uint32_t audio_dma_frame_samples(void)
{
    return s_frame_samples;
}

uint32_t audio_dma_frames(void)
{
    return s_frames;
}

esp_err_t audio_init_rate(uint32_t sample_rate)
{
    return audio_init_cfg(&(audio_config_t){ .sample_rate = sample_rate });
}

esp_err_t audio_init_cfg(const audio_config_t *cfg)
{
    const uint32_t sample_rate = cfg->sample_rate;
    const uint32_t frame_ms = cfg->frame_ms == 5 || cfg->frame_ms == 10 ? cfg->frame_ms : 20;
    const uint32_t frames = cfg->frames ? (cfg->frames < 2 ? 2 : cfg->frames > 16 ? 16 : cfg->frames) : 8;
    if (s_rate) {
        /* TX and RX share BCLK/WS: the port cannot run at two rates. */
        if (s_rate != sample_rate) return ESP_ERR_INVALID_STATE;
        if (s_frame_samples != sample_rate * frame_ms / 1000 || s_frames != frames) {
            ESP_LOGW(TAG, "already running with %u x %u samples of DMA; keeping them", (unsigned)s_frames,
                     (unsigned)s_frame_samples);
        }
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(yk_board_audio_rate_ok(sample_rate), ESP_ERR_INVALID_ARG, TAG, "%u Hz is not supported",
                        (unsigned)sample_rate);
    ESP_RETURN_ON_ERROR(board_init(), TAG, "board");

    /* esp_codec_dev logs every open/close at INFO; keep the console readable */
    esp_log_level_set("I2S_IF", ESP_LOG_WARN);
    esp_log_level_set("Adev_Codec", ESP_LOG_WARN);

    /* One port, both directions, same clocks. This mirrors the reference
     * board's working configuration (TX standard stereo + RX 4-slot TDM,
     * MCLK = 256 x fs, RX BCLK divider 8). */
    i2s_chan_handle_t tx = NULL, rx = NULL;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear    = true;
    chan.dma_desc_num  = frames;                          /* default 8 x 20 ms = 160 ms of headroom against UI load */
    chan.dma_frame_num = sample_rate * frame_ms / 1000;   /* 20 ms: 480 frames at 24 kHz, 320 at 16 kHz */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &tx, &rx), TAG, "i2s channels");

    const i2s_std_gpio_config_t std_gpio = {
        .mclk = BOARD_PIN_I2S_MCLK, .bclk = BOARD_PIN_I2S_BCLK, .ws = BOARD_PIN_I2S_WS,
        .dout = BOARD_PIN_I2S_DOUT, .din = I2S_GPIO_UNUSED,
    };
    i2s_std_config_t tx_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = std_gpio,
    };
    tx_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;

    i2s_tdm_config_t rx_cfg = {
        .clk_cfg  = I2S_TDM_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
                                                        I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3),
        .gpio_cfg = {
            .mclk = BOARD_PIN_I2S_MCLK, .bclk = BOARD_PIN_I2S_BCLK, .ws = BOARD_PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED, .din = BOARD_PIN_I2S_DIN,
        },
    };
    rx_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    rx_cfg.clk_cfg.bclk_div      = 8;
    rx_cfg.slot_cfg.total_slot   = AUDIO_MIC_SLOTS;

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &tx_cfg), TAG, "tx init");
    ESP_RETURN_ON_ERROR(i2s_channel_init_tdm_mode(rx, &rx_cfg), TAG, "rx init");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "tx enable");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "rx enable");

    audio_codec_i2s_cfg_t i2s_cfg = { .port = I2S_NUM_0, .rx_handle = rx, .tx_handle = tx };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(data_if && gpio_if, ESP_FAIL, TAG, "data interface");
    s_data_if = data_if;

    /* ---- ES8311 speaker codec (I2C 0x18) ---- */
    audio_codec_i2c_cfg_t spk_i2c = {
        .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = board_i2c(),
    };
    s_spk_ctrl = audio_codec_new_i2c_ctrl(&spk_i2c);
    ESP_RETURN_ON_FALSE(s_spk_ctrl, ESP_FAIL, TAG, "ES8311 control");
    es8311_codec_cfg_t es8311 = {
        .ctrl_if    = s_spk_ctrl,
        .gpio_if    = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin     = -1, /* not the library: yaykit_speak switches the amplifier (BOARD_PIN_PA_EN); at 24 kHz
                           * yaykit_chime and Breathe still do it themselves (a stopgap, not for new code) */
        .use_mclk   = true,
        .hw_gain    = { .pa_voltage = 3.3, .codec_dac_voltage = 3.3 },
    };
    const audio_codec_if_t *spk_codec = es8311_codec_new(&es8311);
    ESP_RETURN_ON_FALSE(spk_codec, ESP_FAIL, TAG, "ES8311 not responding");
    esp_codec_dev_cfg_t spk_dev = { .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = spk_codec, .data_if = data_if };
    s_spk = esp_codec_dev_new(&spk_dev);
    ESP_RETURN_ON_FALSE(s_spk, ESP_FAIL, TAG, "speaker device");

    /* ---- ES7210 microphone ADC (I2C 0x40), all four inputs ---- */
    audio_codec_i2c_cfg_t mic_i2c = {
        .port = I2C_NUM_0, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = board_i2c(),
    };
    const audio_codec_ctrl_if_t *mic_ctrl = audio_codec_new_i2c_ctrl(&mic_i2c);
    if (mic_ctrl) {
        es7210_codec_cfg_t es7210 = {
            .ctrl_if      = mic_ctrl,
            .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4,
        };
        const audio_codec_if_t *mic_codec = es7210_codec_new(&es7210);
        if (mic_codec) {
            esp_codec_dev_cfg_t mic_dev = { .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = mic_codec, .data_if = data_if };
            s_mic = esp_codec_dev_new(&mic_dev);
            s_mic_codec = mic_codec;
            s_mic_cfg = es7210;
        }
    }
    if (!s_mic) {
        ESP_LOGW(TAG, "ES7210 microphone ADC not available");
    }

    s_rate = sample_rate;
    s_frame_samples = chan.dma_frame_num;
    s_frames = chan.dma_desc_num;
    s_tx = tx;
    i2s_chan_info_t tx_info = { 0 };
    if (i2s_channel_get_info(tx, &tx_info) == ESP_OK) s_tx_dma_bytes = tx_info.total_dma_buf_size;
    ESP_LOGI(TAG, "ready: %u Hz, DMA %u x %u ms, speaker %s, microphones %s", (unsigned)sample_rate,
             (unsigned)frames, (unsigned)frame_ms, s_spk ? "ok" : "-", s_mic ? "ok (4 ch TDM)" : "-");
    return ESP_OK;
}

esp_codec_dev_handle_t audio_speaker(void)
{
    return s_spk;
}

esp_codec_dev_handle_t audio_mic(void)
{
    return s_mic;
}

const audio_codec_ctrl_if_t *audio_speaker_ctrl(void)
{
    return s_spk_ctrl;
}

/* ---------------------------------------------------------------- the microphones, set up once (audio.h) */

/* esp_codec_dev's I2S layer disables a channel before it formats it, and logs "not enabled" when it already was. */
static void i2s_quiet(bool quiet)
{
    esp_log_level_set("i2s_common", quiet ? ESP_LOG_NONE : ESP_LOG_ERROR);
}

static uint32_t tx_dma_bytes(void)
{
    i2s_chan_info_t info = { 0 };
    return s_tx && i2s_channel_get_info(s_tx, &info) == ESP_OK ? info.total_dma_buf_size : 0;
}

/* Opened with the speaker's codec device closed, the microphones leave the transmit channel in their format:
 * esp_codec_dev 1.5.11 makes its data 32 bits wide, so that it clocks 4 x 16-bit TDM, and IDF sizes the DMA by the data
 * width, 8 x 2,560 bytes where the speaker's format has 8 x 1,280 (yaykit_speak's yk_speak_open_for_mic says the same).
 * Not listening, the speaker's format is enough: back to it, as the speaker's own open does (yk_speak_reclaim), and
 * running again, since it clocks the port. With the speaker open the DMA never grew (its data stays 16 bits), so its
 * size alone says the speaker is closed. Returns the DMA's size before, for the log. */
static uint32_t tx_back_to_speaker(void)
{
    const uint32_t was = tx_dma_bytes();
    if (s_mic_listening || !s_tx_dma_bytes || was <= s_tx_dma_bytes) return was;
    esp_codec_dev_sample_info_t fs = { .sample_rate = s_rate, .channel = 2, .bits_per_sample = 16 };
    i2s_quiet(true);
    int r = s_data_if->set_fmt(s_data_if, ESP_CODEC_DEV_TYPE_OUT, &fs); /* stops it, then its format and DMA */
    if (r == ESP_CODEC_DEV_OK && i2s_channel_enable(s_tx) != ESP_OK) r = ESP_CODEC_DEV_DRV_ERR;
    i2s_quiet(false);
    if (r != ESP_CODEC_DEV_OK) ESP_LOGE(TAG, "transmit channel back to the speaker's format: %d", r);
    return was;
}

esp_err_t audio_mic_setup(void)
{
    if (s_mic_set_up) return ESP_OK;
    if (!s_mic || !s_data_if || !s_rate) return ESP_ERR_INVALID_STATE;
    s_mic_fs = (esp_codec_dev_sample_info_t){
        .sample_rate     = s_rate,
        .channel         = AUDIO_MIC_SLOTS,
        .channel_mask    = ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1) |
                           ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(3),
        .bits_per_sample = 16,
    };
    /* The one open: the receive channel's format, the ES7210's sample rate and format, its start (powered, bias on),
     * then the gain. The codec device stays open from here on, so audio_mic() reads; listening is the channel alone. */
    i2s_quiet(true);
    int r = esp_codec_dev_open(s_mic, &s_mic_fs);
    i2s_quiet(false);
    ESP_RETURN_ON_FALSE(r == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "ES7210 set-up: %d", r);
    r = esp_codec_dev_set_in_gain(s_mic, s_mic_gain);
    if (r != ESP_CODEC_DEV_OK) ESP_LOGW(TAG, "ES7210 gain: %d", r);
    s_mic_set_up = s_mic_powered = s_mic_listening = true;
    const esp_err_t off = audio_mic_listen(false);
    /* That open, at boot with the speaker closed, made the transmit channel's DMA twice as big; kept so from here, it
     * was 10,240 bytes less internal RAM until the speaker's first open: under the first TLS handshakes (Homework Buddy
     * 0.2.2, docs/delivery/2026-11-28-作业伙伴-内部RAM-少11KB.md). */
    const uint32_t tx_was = tx_back_to_speaker();
    ESP_LOGI(TAG, "microphones set up: %u Hz, %.0f dB, powered, not listening; transmit DMA %u -> %u bytes",
             (unsigned)s_rate, s_mic_gain, (unsigned)tx_was, (unsigned)tx_dma_bytes());
    return off;
}

esp_err_t audio_mic_listen(bool on)
{
    if (!s_mic_set_up) return ESP_ERR_INVALID_STATE;
    if (on == s_mic_listening) return ESP_OK;
    int r = ESP_CODEC_DEV_OK;
    i2s_quiet(true);
    /* What esp_codec_dev_open() and _close() did to the data interface, and nothing of what they did to the codec. The
     * format first: when the speaker is not playing, that also starts the transmit channel, which clocks the port. */
    if (on) r = s_data_if->set_fmt(s_data_if, ESP_CODEC_DEV_TYPE_IN, &s_mic_fs);
    if (r == ESP_CODEC_DEV_OK) r = s_data_if->enable(s_data_if, ESP_CODEC_DEV_TYPE_IN, on);
    i2s_quiet(false);
    s_mic_listening = on && r == ESP_CODEC_DEV_OK;
    return r == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

bool audio_mic_listening(void)
{
    return s_mic_listening;
}

esp_err_t audio_mic_set_gain(float db)
{
    if (!s_mic_set_up) return ESP_ERR_INVALID_STATE;
    if (db == s_mic_gain) return ESP_OK;
    s_mic_gain = db;
    if (!s_mic_powered) return ESP_OK; /* written at power on */
    s_mic_counts.gain_writes++;
    return esp_codec_dev_set_in_gain(s_mic, db) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

float audio_mic_gain(void)
{
    return s_mic_gain;
}

esp_err_t audio_mic_power(bool on)
{
    if (!s_mic_set_up) return ESP_ERR_INVALID_STATE;
    if (on == s_mic_powered) return ESP_OK;
    if (!on && s_mic_listening) return ESP_ERR_INVALID_STATE;
    int r = s_mic_codec->enable(s_mic_codec, on);
    /* Its start writes each input's gain from a field nothing sets (0 dB; esp_codec_dev 1.5.11, es7210_mic_select):
     * the gain again after it, as esp_codec_dev_open() does. */
    if (r == ESP_CODEC_DEV_OK && on) r = esp_codec_dev_set_in_gain(s_mic, s_mic_gain);
    if (r != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "ES7210 power %s: %d", on ? "on" : "off", r);
        return ESP_FAIL;
    }
    s_mic_powered = on;
    if (on) s_mic_counts.power_ons++;
    else s_mic_counts.power_offs++;
    return ESP_OK;
}

bool audio_mic_powered(void)
{
    return s_mic_powered;
}

esp_err_t audio_mic_reset(void)
{
    if (!s_mic_set_up) return ESP_ERR_INVALID_STATE;
    const bool listening = s_mic_listening;
    s_mic_counts.resets++;
    i2s_quiet(true);
    esp_codec_dev_close(s_mic);       /* the ES7210 stopped, the receive channel off */
    s_mic_codec->close(s_mic_codec); /* ... and closed, so its open runs again: */
    int r = s_mic_codec->open(s_mic_codec, &s_mic_cfg, sizeof(s_mic_cfg)); /* the reset, the clocks, bias, HPFs */
    if (r == ESP_CODEC_DEV_OK) r = esp_codec_dev_open(s_mic, &s_mic_fs); /* format, sample rate, start */
    i2s_quiet(false);
    if (r == ESP_CODEC_DEV_OK) r = esp_codec_dev_set_in_gain(s_mic, s_mic_gain);
    s_mic_powered = r == ESP_CODEC_DEV_OK;
    s_mic_listening = true; /* esp_codec_dev_open() turned the channel on, whatever it returned */
    if (!listening) {
        audio_mic_listen(false);
        tx_back_to_speaker(); /* the open above, as at the set-up */
    }
    if (r != ESP_CODEC_DEV_OK) ESP_LOGE(TAG, "ES7210 reset: %d", r);
    return r == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

void audio_mic_counts(audio_mic_counts_t *out)
{
    *out = s_mic_counts;
}
