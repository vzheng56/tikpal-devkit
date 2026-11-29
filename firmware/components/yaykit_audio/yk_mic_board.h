// Which microphone board a Tikpal R1 has, and what that changes in the capture (docs/delivery/
// 2026-11-23-新麦克风板-反馈和对比测试方案.md 6.5). Plain C, host tested (test/test_mic_board.c).
//
//   r1   the first boards: four microphones in two diagonal differential pairs (slot0, slot2); ADC4 (slot3) is not
//        connected.
//   r1b  the 2026-11 board: three single-ended microphones (slot0 top left, slot2 bottom left, slot3
//        top right), powered from the ES7210's MICBIAS12. Until 11-24 every close of the microphones switched it off,
//        so each open started with a pop: 12–37 ms at full scale on the raw slots, the front end's output back at the
//        floor by 100 ms (6.2 A4). Now the bias stays on between opens (yk_mic_keep.h) and goes off only a while
//        after the screen does; the first 100 ms are still dropped until the pop is measured gone.
//
// The board is told once a boot, on the first open that runs long enough, from slot3: a connected microphone's own
// noise against the chip's floor. Kept in memory only (no NVS, no factory data).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "yk_dsp.h"
#include "yk_fe.h"

typedef enum {
    YK_MIC_BOARD_UNKNOWN = 0,
    YK_MIC_BOARD_R1,
    YK_MIC_BOARD_R1B,
} yk_mic_board_t;

/** "unknown", "r1", "r1b". */
const char *yk_mic_board_name(yk_mic_board_t board);

// ---------------------------------------------------------------- telling the board

/** slot3's A-weighted level (dBFS, RMS against 32768) from FROM_MS to TO_MS after the open (after the dropped start,
 *  before the start cue), always at the ES7210's 30 dB, so the threshold never moves with the gain.
 *  r1b measured about −73 there (6.2 A1, A2); an input with nothing on it is the chip's floor, about −89 (the
 *  loopback's when silent). THRESHOLD: before this merges, an r1 (五号机) must log −86 or under quiet, with Wi-Fi busy
 *  and with the speaker playing (4 dB from the line); if it does not, the way of telling changes, not just this. */
#define YK_MIC_BOARD_ID_SLOT          3
#define YK_MIC_BOARD_ID_GAIN_DB       30.0f
#define YK_MIC_BOARD_ID_FROM_MS       120
#define YK_MIC_BOARD_ID_TO_MS         300
#define YK_MIC_BOARD_R1B_MIN_DBFS     (-82.0f)

typedef struct {
    yk_aweight_t aw;
    uint32_t at;        // samples since the open
    uint32_t from, to;  // the window, in samples since the open
    double sum;         // A-weighted energy in the window
    float x[64];        // a piece of slot3, deinterleaved
    float dbfs;         // the window's level, once the board is known
    yk_mic_board_t board;
} yk_mic_board_id_t;

void yk_mic_board_id_init(yk_mic_board_id_t *id, uint32_t rate);

/** The reads of one open, in order from its first sample: interleaved frames of `slots` channels. Returns the board
 *  once the window is complete (and keeps returning it), YK_MIC_BOARD_UNKNOWN before. The filter runs from the
 *  first sample, so the open's pop has died away by the window. An open that ends sooner decides nothing: the next
 *  one tries again. */
yk_mic_board_t yk_mic_board_id_feed(yk_mic_board_id_t *id, const int16_t *tdm, size_t frames, int slots);

// ---------------------------------------------------------------- what the board changes

/** Dropped at each open: r1b 100 ms (its pop: it would go up ahead of the first word, sit at the head of every
 *  recording and count as a clap for the badge's ear); r1 nothing. Until the board is known, counted as r1b: an r1's
 *  first open after a boot is 0.1 s shorter, once. */
#define YK_MIC_BOARD_DROP_MS 100
/** After a dropped start the front end joins the signal in the middle (yk_fe_resume): its high-passes start settled
 *  on the first kept frame's DC and its output fades in over this long. */
#define YK_MIC_BOARD_FADE_MS 10
uint32_t yk_mic_board_drop_ms(yk_mic_board_t board);

/** The ES7210's gain when the app does not set one: r1b 27 dB, r1 and unknown 30 dB as ever (telling the board needs
 *  30, so an r1b goes to 27 from the open after the one that told it). Why 27 (6.5 point 3, 11-24): r1b's floor is the
 *  microphones' own, 11–17 dB over the chip's, so less gain costs no SNR and leaves more before clipping; the first
 *  word, said softly (`yay firstword` at volume step 3), keeps an early of 1.32 at 27 dB against 1.38 at 30, but falls
 *  to 0.71 at 24. */
float yk_mic_board_gain_db(yk_mic_board_t board);

/** The front end's microphone map: r1b YK_MICS_TIKPAL_R1B; r1 and unknown YK_MICS_TIKPAL_R1_16K as ever (the
 *  combiner does not depend on polarity, so an r1b's first open is no worse for it). */
const yk_mics_t *yk_mic_board_mics(yk_mic_board_t board);

// ---------------------------------------------------------------- the dropped start, full scale

/** Drops whole reads from an open until `ms` of samples are gone (a read that crosses the line goes too). */
typedef struct {
    uint32_t left;  // samples still to drop
} yk_drop_t;

void yk_drop_init(yk_drop_t *d, uint32_t ms, uint32_t rate);
/** True: drop this read of `frames` frames. */
bool yk_drop_take(yk_drop_t *d, size_t frames);

/** Adds, for each slot, the samples at full scale (32767, −32767 or −32768) to counts[slot]. */
void yk_count_full_scale(const int16_t *tdm, size_t frames, int slots, uint32_t *counts);
