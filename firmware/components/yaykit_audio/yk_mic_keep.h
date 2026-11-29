// The microphones kept set up between opens (2026-11-24, docs/delivery/2026-11-24-开机开麦慢-排查.md): the ES7210 is
// set up once and stays powered, an open is the I2S receive channel alone (yaykit_board audio.h, audio_mic_*). What
// that leaves to decide, in plain C (host tested, test/test_mic_keep.c):
//   - an open that reads nothing: every sample of every slot the same, as an ADC with no clock or no power gives. A
//     working ES7210 always has its own noise. Flat that long, the ES7210 is set up again whole, once an open.
//   - its power while the screen is off: about 63 mW running (datasheet, Fs 16 kHz, VDDA 3.3 V), 10 uA powered
//     down. Off once the screen has been off a while, on again when it lights.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** True when every sample of the read is the same value, all slots. */
bool yk_mic_flat(const int16_t *tdm, size_t frames, int slots);

/** Flat reads in a row, and those at the open's start. */
typedef struct {
    uint32_t read_ms, limit_ms;
    uint32_t run_ms;    // flat in a row now
    uint32_t start_ms;  // flat from the open until the first read with something in it (what the open cost in silence)
    bool heard;         // a read with something in it came since the open
    bool tripped;       // yk_mic_flat_feed said "set it up again" this open
} yk_mic_flat_t;

void yk_mic_flat_init(yk_mic_flat_t *f, uint32_t read_ms, uint32_t limit_ms);
/** One read. True once an open: flat for limit_ms in a row, the ES7210 should be set up again. */
bool yk_mic_flat_feed(yk_mic_flat_t *f, bool flat);

/** Whether the ES7210 should be powered: not after the screen has been off off_after_ms (asleep_ms: how long it has
 *  been; 0 when lit). Listening it is powered whatever this says. */
bool yk_mic_power_wanted(bool screen_asleep, int64_t asleep_ms, int64_t off_after_ms);
