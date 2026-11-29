#include "yk_mic_board.h"

#include <math.h>
#include <string.h>

#define PIECE (sizeof(((yk_mic_board_id_t *)0)->x) / sizeof(float))

const char *yk_mic_board_name(yk_mic_board_t board) {
    switch (board) {
    case YK_MIC_BOARD_R1: return "r1";
    case YK_MIC_BOARD_R1B: return "r1b";
    default: return "unknown";
    }
}

void yk_mic_board_id_init(yk_mic_board_id_t *id, uint32_t rate) {
    memset(id, 0, sizeof(*id));
    yk_aweight_init(&id->aw, (float)rate);
    id->from = rate * YK_MIC_BOARD_ID_FROM_MS / 1000;
    id->to = rate * YK_MIC_BOARD_ID_TO_MS / 1000;
}

yk_mic_board_t yk_mic_board_id_feed(yk_mic_board_id_t *id, const int16_t *tdm, size_t frames, int slots) {
    if (id->board != YK_MIC_BOARD_UNKNOWN) return id->board;
    if (slots <= YK_MIC_BOARD_ID_SLOT) return YK_MIC_BOARD_UNKNOWN;  // no slot3 on this layout: never decides
    for (size_t i = 0; i < frames && id->at < id->to;) {
        const size_t n = frames - i < PIECE ? frames - i : PIECE;
        for (size_t k = 0; k < n; k++) id->x[k] = tdm[(i + k) * (size_t)slots + YK_MIC_BOARD_ID_SLOT] / 32768.0f;
        yk_aweight_run(&id->aw, id->x, n);
        for (size_t k = 0; k < n && id->at < id->to; k++, id->at++)
            if (id->at >= id->from) id->sum += (double)id->x[k] * id->x[k];
        i += n;
    }
    if (id->at < id->to) return YK_MIC_BOARD_UNKNOWN;
    const double mean = id->sum / (double)(id->to - id->from);
    id->dbfs = mean > 1e-20 ? (float)(10 * log10(mean)) : -200.0f;
    id->board = id->dbfs > YK_MIC_BOARD_R1B_MIN_DBFS ? YK_MIC_BOARD_R1B : YK_MIC_BOARD_R1;
    return id->board;
}

uint32_t yk_mic_board_drop_ms(yk_mic_board_t board) {
    return board == YK_MIC_BOARD_R1 ? 0 : YK_MIC_BOARD_DROP_MS;
}

float yk_mic_board_gain_db(yk_mic_board_t board) {
    return board == YK_MIC_BOARD_R1B ? 27.0f : 30.0f;
}

const yk_mics_t *yk_mic_board_mics(yk_mic_board_t board) {
    return board == YK_MIC_BOARD_R1B ? &YK_MICS_TIKPAL_R1B : &YK_MICS_TIKPAL_R1_16K;
}

void yk_drop_init(yk_drop_t *d, uint32_t ms, uint32_t rate) {
    d->left = rate * ms / 1000;
}

bool yk_drop_take(yk_drop_t *d, size_t frames) {
    if (!d->left) return false;
    d->left = frames >= d->left ? 0 : d->left - (uint32_t)frames;
    return true;
}

void yk_count_full_scale(const int16_t *tdm, size_t frames, int slots, uint32_t *counts) {
    for (size_t i = 0; i < frames; i++)
        for (int s = 0; s < slots; s++) {
            const int16_t v = tdm[i * (size_t)slots + s];
            if (v >= 32767 || v <= -32767) counts[s]++;
        }
}
