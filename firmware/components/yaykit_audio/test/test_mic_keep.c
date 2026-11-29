// Host tests for the microphones kept set up between opens (yk_mic_keep): a flat read, the set-up-again trigger, and
// the power while the screen is off. Run: bash firmware/components/yaykit_audio/test/run.sh
#include <stdio.h>
#include <string.h>

#include "../yk_mic_keep.h"

static int failures, checks;
#define CHECK(cond)                                                \
    do {                                                           \
        checks++;                                                  \
        if (!(cond)) {                                             \
            failures++;                                            \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
        }                                                          \
    } while (0)

#define SLOTS 4
#define READ  320  // 20 ms at 16 kHz

static int16_t tdm[READ * SLOTS];

static void test_flat(void) {
    memset(tdm, 0, sizeof(tdm));
    CHECK(yk_mic_flat(tdm, READ, SLOTS));  // no clock: zeros
    for (int i = 0; i < READ * SLOTS; i++) tdm[i] = -1;
    CHECK(yk_mic_flat(tdm, READ, SLOTS));  // stuck at one value
    tdm[READ * SLOTS - 1] = 0;
    CHECK(!yk_mic_flat(tdm, READ, SLOTS));  // one sample apart: something came
    memset(tdm, 0, sizeof(tdm));
    tdm[1] = 1;  // slot1 alone (the loopback) has noise
    CHECK(!yk_mic_flat(tdm, READ, SLOTS));
    CHECK(yk_mic_flat(tdm, 1, 1));  // one sample is flat
}

static void test_flat_feed(void) {
    yk_mic_flat_t f;
    yk_mic_flat_init(&f, 20, 300);
    // A start of zeros as the ES7210 picks its clock up again (up to some 100 ms, its state machine), then sound:
    // never set up again, and the start's silence is counted.
    for (int i = 0; i < 5; i++) CHECK(!yk_mic_flat_feed(&f, true));
    CHECK(!yk_mic_flat_feed(&f, false));
    CHECK(f.start_ms == 100 && f.heard && f.run_ms == 0);
    // 14 flat reads (280 ms) do not trip; the 15th (300 ms) does, once.
    for (int i = 0; i < 14; i++) CHECK(!yk_mic_flat_feed(&f, true));
    CHECK(yk_mic_flat_feed(&f, true));
    for (int i = 0; i < 30; i++) CHECK(!yk_mic_flat_feed(&f, true));
    CHECK(f.start_ms == 100);  // what came after the first sound is not the start's

    // Flat from the open on: tripped at 300 ms, the whole start counted.
    yk_mic_flat_init(&f, 20, 300);
    int trips = 0;
    for (int i = 0; i < 20; i++) trips += yk_mic_flat_feed(&f, true);
    CHECK(trips == 1 && !f.heard && f.start_ms == 400);
}

static void test_power(void) {
    const int64_t after = 60000;
    CHECK(yk_mic_power_wanted(false, 0, after));          // lit
    CHECK(yk_mic_power_wanted(true, 59999, after));       // off, not long enough
    CHECK(!yk_mic_power_wanted(true, 60000, after));      // off a minute
    CHECK(yk_mic_power_wanted(false, 600000, after));     // lit again: whatever the old count said
}

int main(void) {
    test_flat();
    test_flat_feed();
    test_power();
    printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "ok", checks, failures);
    return failures ? 1 : 0;
}
