// Host tests for telling the microphone board, the dropped start and the full-scale count (yk_mic_board), and the
// A-weighting they use (yk_dsp). Run: bash firmware/components/yaykit_audio/test/run.sh
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI  // not in strict C11 (glibc)
#define M_PI 3.14159265358979323846
#endif

#include "../yk_dsp.h"
#include "../yk_fe.h"
#include "../yk_mic_board.h"

static int failures, checks;
#define CHECK(cond)                                                \
    do {                                                           \
        checks++;                                                  \
        if (!(cond)) {                                             \
            failures++;                                            \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
        }                                                          \
    } while (0)

#define RATE  16000
#define SLOTS 4
#define READ  320  // 20 ms, as the capture task reads

static unsigned rng = 2024;
static float white(void) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)rng / 4294967296.0f * 2 - 1;
}

/** Gain (dB) of the A-weighting for a sine, measured after it settles. */
static float aweight_db(float hz) {
    yk_aweight_t f;
    yk_aweight_init(&f, RATE);
    static float x[RATE];
    for (int i = 0; i < RATE; i++) x[i] = (float)sin(2 * M_PI * hz * i / RATE);
    yk_aweight_run(&f, x, RATE);
    double in = 0, out = 0;
    for (int i = RATE / 2; i < RATE; i++) {  // the second half: settled
        const double s = sin(2 * M_PI * hz * i / RATE);
        in += s * s;
        out += (double)x[i] * x[i];
    }
    return (float)(10 * log10(out / in));
}

static void test_aweight(void) {
    // IEC 61672 values; the bilinear transform at 16 kHz stays within 0.5 dB up to 4 kHz.
    CHECK(fabsf(aweight_db(1000) - 0.0f) < 0.05f);
    CHECK(fabsf(aweight_db(100) - -19.1f) < 0.3f);
    CHECK(fabsf(aweight_db(50) - -30.2f) < 0.4f);
    CHECK(fabsf(aweight_db(500) - -3.2f) < 0.2f);
    CHECK(fabsf(aweight_db(2000) - 1.2f) < 0.2f);
    CHECK(fabsf(aweight_db(4000) - 1.0f) < 0.6f);
    CHECK(aweight_db(6000) < -3);  // falls short of the analog +0.0 near the Nyquist (as the header says)
}

// One open's slot3 (and the other slots), 20 ms reads, as the capture task hands them over.
static int16_t tdm[RATE * SLOTS];  // one second

/** slot3 = a sine of `amp` (int16 units) at `hz`, the other slots loud noise; the first `pop_ms` at full scale. */
static void make_open(float hz, float amp, int pop_ms) {
    for (int i = 0; i < RATE; i++) {
        for (int s = 0; s < SLOTS; s++) tdm[i * SLOTS + s] = (int16_t)(white() * 20000);
        float v = amp * (float)sin(2 * M_PI * hz * i / RATE);
        if (i < pop_ms * RATE / 1000) v = (i / 40) % 2 ? 32767.0f : -32768.0f;  // a square burst
        tdm[i * SLOTS + 3] = (int16_t)lrintf(v);
    }
}

/** Feeds `ms` of the open in 20 ms reads; returns the board then. */
static yk_mic_board_t feed_ms(yk_mic_board_id_t *id, int ms) {
    yk_mic_board_t b = YK_MIC_BOARD_UNKNOWN;
    for (int at = 0; at < ms * RATE / 1000; at += READ) b = yk_mic_board_id_feed(id, tdm + at * SLOTS, READ, SLOTS);
    return b;
}

/** RMS of a sine with this level in dBFS (against 32768): its amplitude in int16 units. */
static float amp_for(float dbfs) { return 32768.0f * powf(10, dbfs / 20) * sqrtf(2); }

static void test_identify(void) {
    yk_mic_board_id_t id;

    // A microphone's noise on slot3 (r1b, about -73): 1 kHz has no A-weighting, so the level is the sine's.
    make_open(1000, amp_for(-73), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1B);
    CHECK(fabsf(id.dbfs - -73) < 0.5f);
    printf("r1b-like slot3: %.1f dBFS(A)\n", id.dbfs);

    // Nothing on slot3 (r1): silence, and the chip's floor around -89.
    make_open(1000, 0, 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1);
    make_open(1000, amp_for(-89), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1);
    // 1.6 LSB: rounded to int16 the sine is 0, ±1, ±2, whose RMS is -87.3 (its harmonics A-weighted add a little)
    CHECK(id.dbfs > -88.0f && id.dbfs < -86.5f);
    printf("r1-like slot3 (the chip's floor): %.1f dBFS(A)\n", id.dbfs);

    // Either side of the line.
    make_open(1000, amp_for(-80), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1B);
    make_open(1000, amp_for(-84), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1);

    // A-weighted, not flat: 100 Hz at -65 is about -84 dBFS(A), an r1 (slow drift on an empty input is no microphone).
    make_open(100, amp_for(-65), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1);
    CHECK(fabsf(id.dbfs - -84.1f) < 0.5f);

    // The open's pop (100 ms of a full-scale 200 Hz square) is before the window; what the filter still rings with in
    // it is about -94 (a full-scale DC step that long would leave about -86: the 20 Hz poles are slow, which is why an
    // r1 is checked with the device's own `YK_AUDIO board=` line, yk_mic_board.h).
    make_open(1000, 0, 100);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1);
    CHECK(id.dbfs < -90);
    printf("slot3 silent after a full-scale pop: %.1f dBFS(A)\n", id.dbfs);

    // Only slot3 counts: the other slots are loud noise in every case above. Loud slot3 in the window: r1b.
    make_open(1000, amp_for(-20), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1B);

    // An open shorter than 300 ms decides nothing; the decision then stays, whatever comes after.
    make_open(1000, amp_for(-73), 0);
    yk_mic_board_id_init(&id, RATE);
    CHECK(feed_ms(&id, 280) == YK_MIC_BOARD_UNKNOWN);
    CHECK(yk_mic_board_id_feed(&id, tdm + 4480 * SLOTS, READ, SLOTS) == YK_MIC_BOARD_R1B);  // 280-300 ms
    make_open(1000, 0, 0);
    CHECK(feed_ms(&id, 300) == YK_MIC_BOARD_R1B);

    // Reads of another size give the same answer (the window is counted in samples, not reads).
    make_open(1000, amp_for(-73), 0);
    yk_mic_board_id_init(&id, RATE);
    yk_mic_board_t b = YK_MIC_BOARD_UNKNOWN;
    for (int at = 0; at + 77 <= RATE; at += 77) b = yk_mic_board_id_feed(&id, tdm + at * SLOTS, 77, SLOTS);
    CHECK(b == YK_MIC_BOARD_R1B);
    CHECK(fabsf(id.dbfs - -73) < 0.5f);

    // Fewer than four slots: no slot3, never decides.
    yk_mic_board_id_init(&id, RATE);
    CHECK(yk_mic_board_id_feed(&id, tdm, RATE / 2, 2) == YK_MIC_BOARD_UNKNOWN);
}

static void test_board_settings(void) {
    CHECK(!strcmp(yk_mic_board_name(YK_MIC_BOARD_R1), "r1"));
    CHECK(!strcmp(yk_mic_board_name(YK_MIC_BOARD_R1B), "r1b"));
    CHECK(!strcmp(yk_mic_board_name(YK_MIC_BOARD_UNKNOWN), "unknown"));

    // r1: everything as before.
    CHECK(yk_mic_board_drop_ms(YK_MIC_BOARD_R1) == 0);
    CHECK(yk_mic_board_gain_db(YK_MIC_BOARD_R1) == 30.0f);
    CHECK(yk_mic_board_mics(YK_MIC_BOARD_R1) == &YK_MICS_TIKPAL_R1_16K);
    // r1b: the start dropped, 27 dB, its own map.
    CHECK(yk_mic_board_drop_ms(YK_MIC_BOARD_R1B) == 100);
    CHECK(yk_mic_board_gain_db(YK_MIC_BOARD_R1B) == 27.0f);
    CHECK(yk_mic_board_mics(YK_MIC_BOARD_R1B) == &YK_MICS_TIKPAL_R1B);
    // Not known yet: dropped as r1b, but the gain telling needs and the map as ever.
    CHECK(yk_mic_board_drop_ms(YK_MIC_BOARD_UNKNOWN) == 100);
    CHECK(yk_mic_board_gain_db(YK_MIC_BOARD_UNKNOWN) == YK_MIC_BOARD_ID_GAIN_DB);
    CHECK(yk_mic_board_mics(YK_MIC_BOARD_UNKNOWN) == &YK_MICS_TIKPAL_R1_16K);

    // The r1 maps did not move; r1b's: slots 0 and 2, same polarity, loopback on 1, at the rate the capture runs.
    CHECK(YK_MICS_TIKPAL_R1_16K.mic_a == 0 && YK_MICS_TIKPAL_R1_16K.mic_b == 2 && YK_MICS_TIKPAL_R1_16K.sign_b == -1);
    CHECK(YK_MICS_TIKPAL_R1_16K.rate == 16000 && YK_MICS_TIKPAL_R1_16K.reference == 1);
    CHECK(YK_MICS_TIKPAL_R1B.rate == 16000 && YK_MICS_TIKPAL_R1B.slots == 4);
    CHECK(YK_MICS_TIKPAL_R1B.mic_a == 0 && YK_MICS_TIKPAL_R1B.mic_b == 2 && YK_MICS_TIKPAL_R1B.reference == 1);
    CHECK(YK_MICS_TIKPAL_R1B.sign_a == 1 && YK_MICS_TIKPAL_R1B.sign_b == 1);

    // The window sits after the dropped start.
    CHECK(YK_MIC_BOARD_ID_FROM_MS > YK_MIC_BOARD_DROP_MS && YK_MIC_BOARD_ID_TO_MS > YK_MIC_BOARD_ID_FROM_MS);
}

static void test_drop(void) {
    yk_drop_t d;
    // 100 ms at 16 kHz in 20 ms reads: the first five go, the sixth stays, and so on.
    yk_drop_init(&d, 100, RATE);
    int dropped = 0;
    for (int i = 0; i < 5; i++) dropped += yk_drop_take(&d, READ);
    CHECK(dropped == 5);
    CHECK(!yk_drop_take(&d, READ));
    CHECK(!yk_drop_take(&d, READ));
    // Again from the next open.
    yk_drop_init(&d, 100, RATE);
    CHECK(yk_drop_take(&d, READ));
    // r1: nothing dropped.
    yk_drop_init(&d, 0, RATE);
    CHECK(!yk_drop_take(&d, READ));
    // A read across the line goes whole: 100 ms in 30 ms reads drops four (120 ms).
    yk_drop_init(&d, 100, RATE);
    dropped = 0;
    for (int i = 0; i < 6; i++) dropped += yk_drop_take(&d, 480);
    CHECK(dropped == 4);
}

static void test_full_scale(void) {
    int16_t f[6 * SLOTS] = {0};
    f[0 * SLOTS + 0] = 32767;
    f[1 * SLOTS + 0] = -32768;
    f[2 * SLOTS + 0] = -32767;
    f[3 * SLOTS + 0] = 32766;   // not full scale
    f[4 * SLOTS + 2] = 32767;
    f[5 * SLOTS + 3] = -32768;
    f[5 * SLOTS + 1] = -30000;  // loud, not at the top
    uint32_t counts[SLOTS] = {1, 0, 0, 0};  // adds to what is there
    yk_count_full_scale(f, 6, SLOTS, counts);
    CHECK(counts[0] == 4 && counts[1] == 0 && counts[2] == 1 && counts[3] == 1);
}

static void test_settle(void) {
    // A high-pass settled on x0 outputs nothing for x0 from the first sample; at rest it starts with a step.
    yk_biquad_t hp, rest;
    yk_biquad_highpass(&hp, RATE, 100, 0.7071f);
    rest = hp;
    yk_biquad_settle(&hp, 0.3f);
    float x[200], y[200];
    for (int i = 0; i < 200; i++) x[i] = y[i] = 0.3f;
    yk_biquad_run(&hp, x, 200);
    yk_biquad_run(&rest, y, 200);
    float worst = 0;
    for (int i = 0; i < 200; i++) worst = fmaxf(worst, fabsf(x[i]));
    CHECK(worst < 1e-5f);
    CHECK(y[0] > 0.25f);
    // Any biquad: a low shelf settles on its DC gain times x0.
    yk_biquad_t shelf;
    yk_biquad_lowshelf(&shelf, RATE, 300, 6);
    yk_biquad_settle(&shelf, 0.1f);
    for (int i = 0; i < 50; i++) x[i] = 0.1f;
    yk_biquad_run(&shelf, x, 50);
    CHECK(fabsf(x[0] - 0.1f * powf(10, 6 / 20.0f)) < 1e-4f && fabsf(x[49] - x[0]) < 1e-4f);
}

/** Peak of x[from, from + n) in dBFS. */
static float peak_db(const float *x, size_t from, size_t n) {
    float p = 1e-9f;
    for (size_t i = from; i < from + n; i++) p = fmaxf(p, fabsf(x[i]));
    return 20 * log10f(p);
}

#define RESUME_MS 200
static float out_rest[RATE * RESUME_MS / 1000], out_resumed[RATE * RESUME_MS / 1000];

/** The front end (r1b, push-to-talk) over RESUME_MS of `tdm`, resumed (a dropped start) or as it always ran. */
static void run_fe(bool resume, float *out) {
    static yk_fe_t fe;
    yk_fe_config_t cfg;
    yk_fe_config_for(YK_AUDIO_PUSH_TO_TALK, &cfg);
    yk_fe_init(&fe, &YK_MICS_TIKPAL_R1B, &cfg);
    CHECK(!fe.settle && fe.fade_n == 0);  // nothing changes unless asked
    if (resume) yk_fe_resume(&fe, YK_MIC_BOARD_FADE_MS);
    size_t m = 0;
    for (int at = 0; at < RATE * RESUME_MS / 1000; at += READ) m += yk_fe_capture(&fe, tdm + at * SLOTS, READ, out + m);
    CHECK(m == RATE * RESUME_MS / 1000);
}

static void test_resume(void) {
    const size_t n = RATE * RESUME_MS / 1000, bin = RATE / 40;  // 25 ms
    // What is left after the dropped 100 ms on r1b: the microphones' slow drift after power-up (here -30 dBFS,
    // dying away over 100 ms) under their own noise (about -75 dBFS).
    for (size_t i = 0; i < n; i++) {
        const float drift = 0.03f * expf(-(float)i / (RATE / 10));
        for (int s = 0; s < SLOTS; s++) tdm[i * SLOTS + s] = (int16_t)lrintf((drift + white() * 0.0003f) * 32768);
    }
    run_fe(false, out_rest);
    run_fe(true, out_resumed);
    const float first_rest = peak_db(out_rest, 0, bin), first = peak_db(out_resumed, 0, bin);
    printf("front end's first 25 ms on a drifting start: at rest %.1f dBFS, resumed %.1f dBFS\n", first_rest, first);
    CHECK(first_rest > -40);  // the step this takes away (6.5: about -45 on the device)
    CHECK(first < -60);       // 6.5: under -60 counts as done
    for (size_t b = 1; b < n / bin; b++) CHECK(peak_db(out_resumed, b * bin, bin) < -60);

    // The fade: a tone whose frames have no DC settles the filters at rest, so the resumed output is the same signal
    // faded in over 10 ms (160 samples), and identical after.
    for (size_t i = 0; i < n; i++)
        for (int s = 0; s < SLOTS; s++)
            tdm[i * SLOTS + s] = (int16_t)lrintf(8000 * sinf(2 * (float)M_PI * 1000 * (float)i / RATE));
    run_fe(false, out_rest);
    run_fe(true, out_resumed);
    const size_t fade = RATE * YK_MIC_BOARD_FADE_MS / 1000;
    float worst = 0;
    for (size_t i = 0; i < n; i++) {
        const float want = i < fade ? out_rest[i] * (float)(i + 1) / (float)fade : out_rest[i];
        worst = fmaxf(worst, fabsf(out_resumed[i] - want));
    }
    CHECK(worst < 1e-5f);
}

int main(void) {
    test_settle();
    test_resume();
    test_aweight();
    test_identify();
    test_board_settings();
    test_drop();
    test_full_scale();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
