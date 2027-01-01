// The shared notices' words in each of the four languages (yk_notice.h), held to the widths the shared font draws
// (yay/test/text_width.h, as Yay's own test_words_fit.c and yaykit_app's test_grant.c), and the notice line's height
// worked out from them (总策划 2026-11-22: the line goes up until one line holds the widest notice, never smaller words
// nor two lines). The line is 18 px; yk_notice_create() puts its label's top at y - 18 and its line box is the font's
// own line height, 26 px (YK_NOTICE_LINE_H: Noto Sans SC's ascent 1160 and descent 288 to the 1000 of an em, which
// LVGL's TinyTTF truncates), not the 1.2 em it was first counted as. Both edges of that box inside the content circle
// (r 200), at least 8 px to spare on each side of the widest notice: the lowest y that allows is the line's,
// YK_NOTICE_Y. Every notice, in every language, fits there; one added since that does not fails here, and the line
// goes up again. test_ui.c checks the eight characters and the rougher 0.5 em widths.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "text_width.h"
#include "yk_each_lang.h"
#include "yk_more_logic.h"  // 「我的应用」's line below the name (0.3.4 第 5 份)
#include "yk_rings.h"       // the app ring's middle (0.3.10)
#include "yk_notice.h"
#include "yk_round.h"

static int checks, failures;
#define CHECK(c)                                                         \
    do {                                                                 \
        checks++;                                                        \
        if (!(c)) {                                                      \
            failures++;                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
        }                                                                \
    } while (0)

#define MARGIN 8  // px to spare on each side of the line's words

/** How wide a row of the content circle is `d` px from its centre: 2 x sqrt(200^2 - d^2) (round-screen spec 2). */
static double row(double d) {
    d = fabs(d);
    return d >= YK_R_CONTENT ? 0 : 2 * sqrt((double)YK_R_CONTENT * YK_R_CONTENT - d * d);
}

/** How wide a line at `y` may be: the narrower of its line box's two edges. */
static double room(int y) {
    const double top = y - YK_SIZE_STATUS, bottom = top + YK_NOTICE_LINE_H;
    const double a = row(top - YK_CY), b = row(bottom - YK_CY);
    return a < b ? a : b;
}

/** The lowest y (the farthest down the glass) where one line `w` px wide fits with MARGIN on each side; -1: nowhere. */
static int lowest_y(double w) {
    int y = -1;
    for (int at = YK_CY; at < 2 * YK_CY; at++)
        if (room(at) >= w + 2 * MARGIN) y = at;
    return y;
}

int main(void) {
    // The line box as LVGL makes it, and where yk_notice.h says it is.
    CHECK(YK_NOTICE_LINE_H == YK_SIZE_STATUS * (1160 + 288) / 1000);
    CHECK(YK_NOTICE_TOP == YK_NOTICE_Y - YK_SIZE_STATUS && YK_NOTICE_BOTTOM == YK_NOTICE_TOP + YK_NOTICE_LINE_H);
    // The widest notice in any of the four languages, and the lowest y that holds it.
    double widest = 0;
    char widest_is[96] = "";
    YK_EACH_LANG(en) {
        for (int k = 0; k < YK_NOTICE_COUNT; k++) {
            const char *text = yk_notice_text((yk_notice_t)k, en);
            if (!text) continue;
            const double w = text_width(text, YK_SIZE_STATUS);
            if (w > widest) {
                widest = w;
                snprintf(widest_is, sizeof(widest_is), "notice %d in %s", k, YK_EACH_LANG_NAME());
            }
        }
        // 点数周清 (方案第八节): NO_CREDITS with when the points come back (yk_notice_no_credits, the override), every
        // weekday: on the same line, so as narrow as the widest above or the line would have to go up.
        for (int when = YK_CREDITS_BACK_UNKNOWN; when <= YK_CREDITS_BACK_IN_A_WEEK; when++)
            for (int day = 0; day < 7; day++) {
                char text[128];
                const double w =
                    text_width(yk_credits_back_words((yk_credits_back_t)when, day, true, en, text, sizeof(text)), YK_SIZE_STATUS);
                CHECK(text[0]);
                if (w > widest) {
                    widest = w;
                    snprintf(widest_is, sizeof(widest_is), "「%s」 in %s", text, YK_EACH_LANG_NAME());
                }
            }
    }
    const int lowest = lowest_y(widest);
    const double line = room(YK_NOTICE_Y);
    printf("yk_notice words: the widest %.0f px (%s) fits down to y %d; the line at y %d (box %d..%d): %.0f px\n",
           widest, widest_is, lowest, YK_NOTICE_Y, YK_NOTICE_TOP, YK_NOTICE_BOTTOM, line);
    CHECK(lowest > 0 && YK_NOTICE_Y <= lowest);  // no lower than the widest allows
    // 2026-11-22: Spanish 「Primero agrégame en la app Tikpal」 (not added), 310 px: y 340. Narrower words since leave
    // the line where it is (the extensions are laid out around it) and say so.
    if (YK_NOTICE_Y < lowest) printf("  the line could go down to y %d\n", lowest);
    // Every notice, in every language, there: one line, both edges inside, MARGIN to spare each side.
    YK_EACH_LANG(en) {
        printf("  %-7s", YK_EACH_LANG_NAME());
        for (int k = 0; k < YK_NOTICE_COUNT; k++) {
            const char *text = yk_notice_text((yk_notice_t)k, en);
            if (!text) continue;
            const double w = text_width(text, YK_SIZE_STATUS);
            CHECK(text[0] && w + 2 * MARGIN <= line);
            if (w + 2 * MARGIN > line) printf("\n  notice %d too wide at y %d: %.0f px of %.0f\n", k, YK_NOTICE_Y, w, line);
            printf(" %d:%.0f", k, w);
        }
        printf("\n");
        // ... and the points' lines (点数周清): the widest weekday of each, one line, both edges inside.
        for (int when = YK_CREDITS_BACK_UNKNOWN; when <= YK_CREDITS_BACK_IN_A_WEEK; when++) {
            char text[128], widest_day[128] = "";
            double most = 0;
            for (int day = 0; day < 7; day++) {
                const double w = text_width(yk_credits_back_words((yk_credits_back_t)when, day, true, en, text, sizeof(text)),
                                            YK_SIZE_STATUS);
                CHECK(w + 2 * MARGIN <= line);
                if (w > most) most = w, snprintf(widest_day, sizeof(widest_day), "%s", text);
            }
            printf("          「%s」 %.0f px of %.0f%s\n", widest_day, most, line, most + 2 * MARGIN > line ? "  TOO WIDE" : "");
        }
    }
    // 两套部署 · 语音单独同意 V3: yaykit.notice.voiceConsent, the table's own words in the four languages.
    YK_EACH_LANG(en) CHECK(yk_notice_text(YK_NOTICE_VOICE_CONSENT, en) && yk_notice_text(YK_NOTICE_VOICE_CONSENT, en)[0]);
    // 「我的应用」 (0.3.4 第 5 份): the line below a recommended app's name, 22 px at y 100, whole in its room
    // (yk_more_line_room: the content circle there, 300 px at most), never cut by yk_text_fit: not measured (推荐 ·
    // 要等一会儿, the longest) and the longest estimates.
    const double more_room = yk_more_line_room(YK_MORE_STATE_Y, 22 * (1160 + 288) / 1000);
    YK_EACH_LANG(en) {
        static const int ETA[] = {0, 50, 75, 540, 600};
        for (int k = 0; k < (int)(sizeof(ETA) / sizeof(ETA[0])); k++) {
            char line[96];
            const double w = text_width(yk_more_recommended_line(ETA[k], en, line, sizeof(line)), 22);
            CHECK(w <= more_room);
            if (w > more_room || !ETA[k]) printf("  %-7s 「%s」 %.0f px of %.0f\n", YK_EACH_LANG_NAME(), line, w, more_room);
        }
    }
    // The app ring's three (Yay 0.3.10, yk_apps_note): two lines in the middle, broken in the string table, each whole in
    // its room as a pressed app's name is (YK_RINGS_WORDS_W at YK_RINGS_NAME_PX), in all four languages; no word cut.
    static const yk_str_t RING[] = {YK_STR_YAYKIT_APPS_NOTE_CARD, YK_STR_YAYKIT_APPS_NOTE_LIST, YK_STR_YAYKIT_APPS_NOTE_OFFLINE};
    CHECK(2 * (YK_RINGS_NAME_PX * (1160 + 288) / 1000) <= YK_RINGS_WORDS_H);
    YK_EACH_LANG(en) {
        printf("  %-7s ring:", YK_EACH_LANG_NAME());
        for (int k = 0; k < 3; k++) {
            const char *text = yk_word_in(en, RING[k]), *nl = strchr(text, '\n');
            CHECK(nl && nl > text && nl[1] && !strchr(nl + 1, '\n'));
            if (!nl) continue;
            char one[64];
            snprintf(one, sizeof(one), "%.*s", (int)(nl - text), text);
            const double a = text_width(one, YK_RINGS_NAME_PX), b = text_width(nl + 1, YK_RINGS_NAME_PX);
            CHECK(a <= YK_RINGS_WORDS_W && b <= YK_RINGS_WORDS_W);
            CHECK((int)(nl - text) < 64 && strlen(nl + 1) < 64);  // yk_apps.c's words_t
            printf(" 「%s」%.0f 「%s」%.0f%s", one, a, nl + 1, b, a > YK_RINGS_WORDS_W || b > YK_RINGS_WORDS_W ? " TOO WIDE" : "");
        }
        printf(" of %d\n", YK_RINGS_WORDS_W);
    }
    printf("yk_notice words: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
