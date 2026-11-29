#include "yk_mic_keep.h"

bool yk_mic_flat(const int16_t *tdm, size_t frames, int slots) {
    const size_t n = frames * (size_t)slots;
    for (size_t i = 1; i < n; i++)
        if (tdm[i] != tdm[0]) return false;
    return true;
}

void yk_mic_flat_init(yk_mic_flat_t *f, uint32_t read_ms, uint32_t limit_ms) {
    *f = (yk_mic_flat_t){.read_ms = read_ms, .limit_ms = limit_ms};
}

bool yk_mic_flat_feed(yk_mic_flat_t *f, bool flat) {
    if (!flat) {
        f->run_ms = 0;
        f->heard = true;
        return false;
    }
    f->run_ms += f->read_ms;
    if (!f->heard) f->start_ms += f->read_ms;
    if (f->tripped || f->run_ms < f->limit_ms) return false;
    f->tripped = true;
    return true;
}

bool yk_mic_power_wanted(bool screen_asleep, int64_t asleep_ms, int64_t off_after_ms) {
    return !(screen_asleep && asleep_ms >= off_after_ms);
}
