// Host tests for 「我的应用」 (yk_more_logic.c): the honeycomb's places, sizes, what shows, touches, drags, the words.
// Run: bash test/run.sh
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yk_apps_logic.h"
#include "yk_more_logic.h"
#include "yk_round.h"
#include "yk_each_lang.h"

static int failures, checks;
#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                  \
    } while (0)

/** 16 px: a Chinese character 16, a Latin letter 9 (as test_apps.c), a space 4 and 「·」 15 (measured on the device:
 *  「在圆屏上 · 点一下打开」 is 167 px); `ctx` the size. */
static int width_at(uint32_t cp, void *ctx) {
    const int px = (int)(intptr_t)ctx;
    if (cp == ' ') return px / 4;
    if (cp == 0xB7) return px * 15 / 16;
    return cp < 0x80 ? (px * 9 + 8) / 16 : px;
}

static int hex_dist(yk_hex_t h) {
    const int a = abs(h.q), b = abs(h.r), c = abs(h.q + h.r);
    return a > b ? (a > c ? a : c) : (b > c ? b : c);
}

static void test_places(void) {
    // The prototype's first ring: right, upper right, upper left, left, lower left, lower right.
    static const int ring1[7][2] = {{0, 0}, {1, 0}, {1, -1}, {0, -1}, {-1, 0}, {-1, 1}, {0, 1}};
    for (int i = 0; i < 7; i++) CHECK(yk_more_place(i).q == ring1[i][0] && yk_more_place(i).r == ring1[i][1]);
    // Every place once, ring by ring outwards, each step to a neighbour along the ring.
    for (int i = 0; i < YK_MORE_MAX; i++) {
        const yk_hex_t a = yk_more_place(i);
        for (int j = 0; j < i; j++) {
            const yk_hex_t b = yk_more_place(j);
            CHECK(a.q != b.q || a.r != b.r);
        }
        if (i > 0) CHECK(hex_dist(a) >= hex_dist(yk_more_place(i - 1)));
    }
    CHECK(hex_dist(yk_more_place(7)) == 2 && hex_dist(yk_more_place(18)) == 2 && hex_dist(yk_more_place(19)) == 3);
    // On the screen: the middle at (233, 270) since 0.1.18 (the two lines above it); neighbours a step apart.
    float x, y, x2, y2;
    yk_more_at(yk_more_place(0), 0, 0, &x, &y);
    CHECK(fabsf(x - 233) < 0.01f && fabsf(y - 270) < 0.01f);
    for (int i = 1; i <= 6; i++) {
        yk_more_at(yk_more_place(i), 0, 0, &x2, &y2);
        CHECK(fabsf(hypotf(x2 - x, y2 - y) - YK_MORE_STEP) < 0.6f);
    }
    // The interaction draft's 「我的应用」 board: the first ring's lower pair at (185, 353), (281, 353).
    yk_more_at(yk_more_place(5), 0, 0, &x2, &y2);
    CHECK(lroundf(x2) == 185 && lroundf(y2) == 353);
    yk_more_at(yk_more_place(6), 0, 0, &x2, &y2);
    CHECK(lroundf(x2) == 281 && lroundf(y2) == 353);
}

static void test_sizes(void) {
    CHECK(lroundf(yk_more_size(0)) == 116 && lroundf(yk_more_size(YK_MORE_STEP)) == 80);
    CHECK(lroundf(yk_more_size(YK_MORE_STEP * 1.7320508f)) == 60 && lroundf(yk_more_size(YK_MORE_STEP * 2)) == 46);
    CHECK(lroundf(yk_more_size(400)) == 46);
    float last = yk_more_size(0);
    for (float d = 0.5f; d < 300; d += 0.5f) {
        const float s = yk_more_size(d);
        CHECK(s <= last && last - s < 0.5f);  // smaller outwards, smoothly
        last = s;
    }
    CHECK(yk_more_opa(0) == 255 && yk_more_opa(150) == 255 && yk_more_opa(300) == YK_MORE_DIM_OPA);
    CHECK(yk_more_opa(170) < 255 && yk_more_opa(170) > YK_MORE_DIM_OPA);
    CHECK(yk_more_glyph_px(116) == 36 && yk_more_glyph_px(80) == 28 && yk_more_glyph_px(60) == 22 && yk_more_glyph_px(46) == 16);
}

/** Wherever it rests (each app in the middle in turn), every app drawn is on the glass, clear of the title and the
 *  two lines; about 19 at most are drawn. */
/** Autofocus: sizes and light by the distance from the middle on the screen. At rest it is the old look (each app's
 *  distance from the one in the middle); halfway between two, both are mid-sized and neither fully lit. */
static void test_autofocus(void) {
    for (int focus = 0; focus < 19; focus++) {
        float ox, oy;
        yk_more_offset_for(focus, &ox, &oy);
        for (int j = 0; j < 37; j++) {
            float x, y;
            yk_more_at(yk_more_place(j), ox, oy, &x, &y);
            CHECK(fabsf(yk_more_from_middle(x, y) - yk_more_apart(j, focus)) < 0.01f);
        }
    }
    CHECK(yk_more_lit(0) == 1.0f && yk_more_lit(YK_MORE_LIT_R) == 0 && yk_more_lit(200) == 0 && yk_more_lit(-3) == 1.0f);
    float last = yk_more_lit(0), last_size = yk_more_size(0);
    for (float d = 0.5f; d <= 200; d += 0.5f) {  // never brighter nor bigger farther out, no jumps
        const float l = yk_more_lit(d), size = yk_more_size(d);
        CHECK(l <= last && last - l < 0.03f);
        CHECK(size <= last_size && last_size - size < 0.5f);
        last = l, last_size = size;
    }
    // Dragged halfway from the middle one to its right neighbour: the two at the same distance, the same size between
    // 116 and 80, neither lit.
    float ox0, oy0, ox1, oy1, x0, y0, x1, y1;
    yk_more_offset_for(0, &ox0, &oy0);
    yk_more_offset_for(1, &ox1, &oy1);
    const float ox = (ox0 + ox1) / 2, oy = (oy0 + oy1) / 2;
    yk_more_at(yk_more_place(0), ox, oy, &x0, &y0);
    yk_more_at(yk_more_place(1), ox, oy, &x1, &y1);
    const float d0 = yk_more_from_middle(x0, y0), d1 = yk_more_from_middle(x1, y1);
    CHECK(fabsf(d0 - d1) < 0.01f && fabsf(yk_more_size(d0) - 98) < 0.5f && yk_more_lit(d0) == 0);
}

/** Eight sizes of first characters and icons: the four at rest exactly as before, the others between them only near
 *  the middle; a tap opens at once what is on the device. */
static void test_size_classes(void) {
    CHECK(yk_more_size_class(116) == 0 && yk_more_size_class(80) == 2 && yk_more_size_class(60) == 4);
    CHECK(yk_more_size_class(46) == 7 && yk_more_size_class(30) == 7 && yk_more_size_class(130) == 0);
    CHECK(yk_more_size_class(98) == 1 && yk_more_size_class(70) == 3 && yk_more_size_class(55) == 5 && yk_more_size_class(50) == 6);
    CHECK(yk_more_class_at_rest(0) && !yk_more_class_at_rest(1) && yk_more_class_at_rest(2) && !yk_more_class_at_rest(3));
    CHECK(yk_more_class_at_rest(4) && !yk_more_class_at_rest(5) && !yk_more_class_at_rest(6) && yk_more_class_at_rest(7));
    // The rest sizes' classes are at rest; growing, the class never goes back up, and never skips more than one.
    for (int i = 0; i < 37; i++) CHECK(yk_more_class_at_rest(yk_more_size_class(yk_more_size(yk_more_apart(i, 0)))));
    int last = yk_more_size_class(20);
    for (float size = 20.5f; size <= 126; size += 0.5f) {
        const int c = yk_more_size_class(size);
        CHECK(c <= last && last - c <= 1);
        last = c;
    }
    // First characters: the old four at rest; between them sizes Yay's pages already use (no new font size).
    static const int USED[] = {36, 32, 28, 24, 22, 20, 18, 16};
    for (float size = 30; size <= 126; size += 1) {
        const int px = yk_more_glyph_px(size);
        bool known = false;
        for (size_t k = 0; k < sizeof(USED) / sizeof(USED[0]); k++) known |= px == USED[k];
        CHECK(known);
    }
    CHECK(yk_more_opens_at_once(YK_MORE_SLOT) && yk_more_opens_at_once(YK_MORE_CACHE));
    CHECK(!yk_more_opens_at_once(YK_MORE_CLOUD) && !yk_more_opens_at_once(YK_MORE_SOON));
    CHECK(YK_MORE_HALO_OPA == 77);  // 30 % (BOSS-2 10-26)
}

static void test_shown(void) {
    const int n = 30;
    int most = 0;
    for (int f = 0; f < n; f++) {
        float ox, oy;
        yk_more_offset_for(f, &ox, &oy);
        CHECK(yk_more_nearest(n, ox, oy) == f);
        int shown = 0;
        for (int i = 0; i < n; i++) {
            float x, y;
            yk_more_at(yk_more_place(i), ox, oy, &x, &y);
            if (!yk_more_shown(x, y)) continue;
            shown++;
            const float r = yk_more_size(yk_more_apart(i, f)) / 2;
            CHECK(fabsf(yk_more_apart(i, f) - hypotf(x - YK_MORE_CX, y - YK_MORE_CY)) < 0.01f);  // at rest: on screen
            CHECK(hypotf(x - YK_CX, y - YK_CY) + r <= YK_R_BAND);  // inside the rim's band: the rim never covered
            CHECK(y - r - YK_MORE_HALO_W >= YK_MORE_STATE_Y + 30);    // below the two lines (22 px: 30 tall)
            if (i == f) CHECK(lroundf(r * 2) == 116);
        }
        CHECK(shown >= 3);  // an app at the edge has fewer around it
        if (shown > most) most = shown;
    }
    printf("  most shown at rest: %d\n", most);
    CHECK(most <= 19);
    // Far from the middle, not drawn.
    CHECK(!yk_more_shown(233, 100) && !yk_more_shown(233, 430) && !yk_more_shown(20, 270) && yk_more_shown(233, 270));
    CHECK(yk_more_shown(233, 187) && yk_more_shown(185, 353) && yk_more_shown(233, 380));
    CHECK(!yk_more_shown(233, 424) && !yk_more_shown(233 + 190, 270));  // reaching into the rim band
}

static void test_touch_and_drag(void) {
    const int n = 30;
    float ox = 0, oy = 0;
    CHECK(yk_more_apart(0, 1) == YK_MORE_STEP && yk_more_apart(3, 3) == 0 && yk_more_apart(2, 9) == yk_more_apart(9, 2));
    CHECK(yk_more_hit(n, 0, ox, oy, 233, 270) == 0);
    CHECK(yk_more_hit(n, 0, ox, oy, 233 + 96, 270) == 1);   // right of the middle
    CHECK(yk_more_hit(n, 0, ox, oy, 233, 270 + 70) == -1);  // between the lower pair
    CHECK(yk_more_hit(n, 0, ox, oy, 233, 110) == -1);       // the words above
    CHECK(yk_more_hit(3, 0, ox, oy, 233 - 96, 270) == -1);  // only three apps: nothing to the left
    // Dragged a step left with app 0 still the middle one: app 1 under the middle, at its own size (80, not 116).
    CHECK(yk_more_hit(n, 0, -YK_MORE_STEP, 0, 233 + 30, 270) == 1 && yk_more_hit(n, 0, -YK_MORE_STEP, 0, 233 + 45, 270) == -1);
    CHECK(yk_more_hit(n, 1, -YK_MORE_STEP, 0, 233 + 45, 270) == 1);  // ... with it the middle one: 116
    // A drag past the honeycomb's edge is held within reach; a small one is not.
    ox = 2000, oy = -1500;
    yk_more_clamp(n, &ox, &oy);
    CHECK(hypotf(ox, oy) < 400 && hypotf(ox, oy) > 200);
    ox = 30, oy = 20;
    yk_more_clamp(n, &ox, &oy);
    CHECK(ox == 30 && oy == 20);
    ox = 300, oy = 0;
    yk_more_clamp(1, &ox, &oy);  // one app: it stays near the middle
    CHECK(hypotf(ox, oy) <= YK_MORE_STEP / 2 + 0.01f);
    // Let go: the nearest app comes to the middle.
    yk_more_offset_for(4, &ox, &oy);
    CHECK(yk_more_nearest(n, ox + 20, oy - 25) == 4);
    float x, y;
    CHECK(!yk_more_move(0, 0, 90, -78, 160, &x, &y) && x > 45 && x < 90);
    CHECK(yk_more_move(0, 0, 90, -78, YK_MORE_MOVE_MS, &x, &y) && x == 90 && y == -78);
    CHECK(yk_more_ease(0) == 0 && yk_more_ease(YK_MORE_MOVE_MS) == 1);
    // In and out: half way at half the time; never back, and no frame (~30 ms) a fifth of the way.
    CHECK(fabsf(yk_more_ease(YK_MORE_MOVE_MS / 2) - 0.5f) < 0.01f && yk_more_ease(YK_MORE_MOVE_MS / 4) < 0.16f);
    float last = 0;
    for (int t = 0; t <= YK_MORE_MOVE_MS; t += 5) {
        const float k = yk_more_ease(t);
        CHECK(k >= last && k - yk_more_ease(t > 30 ? t - 30 : 0) < 0.2f);
        last = k;
    }
}

static void test_words(void) {
    char out_name[64];
    // The two lines above the honeycomb (0.1.18): their glyphs in the content circle at their sizes (24, 22: 33 and 30
    // tall), the line below the name's, and both above the apps at rest.
    const int name_room = yk_more_line_room(YK_MORE_NAME_Y, 33), state_room = yk_more_line_room(YK_MORE_STATE_Y, 30);
    printf("  rooms: name %d, state %d px\n", name_room, state_room);
    CHECK(name_room >= 200 && state_room >= 290);
    CHECK(YK_MORE_NAME_Y + 33 <= YK_MORE_STATE_Y + 4);
    CHECK(yk_text_fit("面对面翻译", width_at, (void *)(intptr_t)24, 1000, out_name, sizeof(out_name)) <= name_room);
    char out[96];
    YK_EACH_LANG(en)
        for (int w = 0; w <= YK_MORE_SOON; w++)
            for (int cur = 0; cur < 2; cur++)
                for (int pv = 0; pv < 2; pv++) {
                    const char *t = yk_more_state_text((yk_more_where_t)w, cur, pv, en);
                    CHECK(t[0] && yk_text_fit(t, width_at, (void *)(intptr_t)22, 1000, out, sizeof(out)) <= state_room);
                }
    CHECK(yk_text_fit("在圆屏上 · 点一下打开", width_at, (void *)(intptr_t)16, 1000, out, sizeof(out)) == 167);
    CHECK(!strcmp(yk_more_state_text(YK_MORE_CACHE, false, false, false), "几秒就好"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_CLOUD, false, false, false), "大约二十秒"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_SLOT, true, false, false), "正在用"));
    // A preview says what any other says (Yay 0.1.18, fix 5: no 预览版 on the screen); one coming soon says only that.
    CHECK(!strcmp(yk_more_state_text(YK_MORE_CLOUD, false, true, false), "大约二十秒"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_CACHE, false, true, false), "几秒就好"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_SLOT, false, true, false), "已装好 · 点一下打开"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_SLOT, false, true, true), "Installed · tap to open"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_SOON, false, false, false), "即将推出"));
    CHECK(!strcmp(yk_more_state_text(YK_MORE_SOON, false, false, true), "Coming soon"));
    // The shake: back where it was, never farther than YK_MORE_SHAKE_PX.
    CHECK(yk_more_shake(0) == 0 && yk_more_shake(YK_MORE_SHAKE_MS) == 0 && yk_more_shake(-5) == 0);
    float most = 0;
    for (int ms = 0; ms <= YK_MORE_SHAKE_MS; ms += 4) most = fmaxf(most, fabsf(yk_more_shake(ms)));
    CHECK(most > YK_MORE_SHAKE_PX / 2 && most <= YK_MORE_SHAKE_PX);
    CHECK(yk_more_line_room(0, 20) == 0 && yk_more_line_room(YK_CY - 10, 20) == YK_MORE_LINE_W);
}

static int at(const yk_more_item_t *out, int n, const char *slug);

static void test_pick(void) {
    yk_catalog_t cat = {.count = 5, .lang = "zh"};
    const char *slugs[] = {"language-buddy", "breathe", "party-play", "translator", "yay"};
    const char *names[] = {"口语陪练", "呼吸之间", "聚会玩", "面对面翻译", "Yay"};
    for (int i = 0; i < cat.count; i++) strcpy(cat.app[i].slug, slugs[i]), strcpy(cat.app[i].name, names[i]);
    // In a slot (Party Play used last), in the cache (one of them also in a slot), then the catalog's on neither. The
    // cache's homework-buddy is not in the catalog: not on the page while there is one (0.3.3, 【定案 21:48】).
    const yk_apps_slot_t inst[] = {{"breathe", 100}, {"party-play", 200}, {"yay", 999}};
    const char *const cached[] = {"homework-buddy", "breathe", "+more", "", "yay"};
    yk_more_item_t out[YK_MORE_MAX];
    int n = yk_more_pick(inst, 3, cached, 5, &cat, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 4);
    CHECK(!strcmp(out[0].slug, "party-play") && out[0].where == YK_MORE_SLOT && !strcmp(out[0].name, "聚会玩"));
    CHECK(!strcmp(out[1].slug, "breathe") && out[1].where == YK_MORE_SLOT);
    CHECK(!strcmp(out[2].slug, "language-buddy") && out[2].where == YK_MORE_CLOUD && !strcmp(out[2].name, "口语陪练"));
    CHECK(!strcmp(out[3].slug, "translator") && out[3].where == YK_MORE_CLOUD);
    // No catalog: what is on the device, the cache's too, as before (no name: none known)
    n = yk_more_pick(inst, 3, cached, 5, NULL, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 3 && !strcmp(out[2].slug, "homework-buddy") && out[2].where == YK_MORE_CACHE && !out[2].name);
    for (int i = 0; i < n; i++) CHECK(!out[i].current);
    // A limit; nothing at all (never online, nothing installed).
    CHECK(yk_more_pick(inst, 3, cached, 5, &cat, NULL, 0, out, 2) == 2 && !strcmp(out[1].slug, "breathe"));
    CHECK(yk_more_pick(NULL, 0, NULL, 0, NULL, NULL, 0, out, YK_MORE_MAX) == 0);
    // The planned ones last (A2), as given; one the store or the device has already is theirs.
    const yk_more_item_t planned[] = {
        {.slug = "party-play", .name = "聚会玩", .where = YK_MORE_CLOUD},
        {.slug = "homework-buddy", .name = "作业伙伴", .where = YK_MORE_SOON},
        {.slug = "translator", .name = "面对面翻译", .where = YK_MORE_SOON},  // in the catalog now: the catalog's
        {.slug = "ai-remote", .name = "AI 遥控器", .where = YK_MORE_SOON, .glyph = "遥"},
    };
    cat.app[3].channel = YK_CHANNEL_PREVIEW;  // translator: a preview only
    n = yk_more_pick(inst, 3, cached, 5, &cat, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 6);
    if (n == 6) {
        CHECK(!strcmp(out[3].slug, "translator") && out[3].where == YK_MORE_CLOUD && out[3].preview);
        CHECK(!out[0].preview && !out[2].preview);
        // the cache's homework-buddy left out (not in the catalog): the planned one, coming soon, as for any device
        CHECK(!strcmp(out[4].slug, "homework-buddy") && out[4].where == YK_MORE_SOON);
        CHECK(!strcmp(out[5].slug, "ai-remote") && out[5].where == YK_MORE_SOON && out[5].glyph && !strcmp(out[5].glyph, "遥"));
    }
    n = yk_more_pick(inst, 3, cached, 5, NULL, planned, 4, out, YK_MORE_MAX);  // no catalog: downloaded, not coming soon
    CHECK(at(out, n, "homework-buddy") >= 0 && out[at(out, n, "homework-buddy")].where == YK_MORE_CACHE);
    for (int i = 0; i < n; i++) CHECK(strcmp(out[i].slug, "party-play") || out[i].where == YK_MORE_SLOT);  // in a slot
    // Nothing on the device, never online: the planned ones alone.
    CHECK(yk_more_pick(NULL, 0, NULL, 0, NULL, planned, 4, out, YK_MORE_MAX) == 4 && out[0].where == YK_MORE_CLOUD);
}

/** 项目总策划【定案 21:48】(Yay 0.3.3): the packages kept on the device (the flash cache's and the card's) the catalog does
 *  not list are not on the page while there is a catalog (the card holds more than the store's 8; kept, not deleted);
 *  those it lists are, as downloaded; in a slot always; no catalog (never fetched, not read): what is on the device. */
static void test_pick_kept(void) {
    yk_catalog_t cat = {.count = 8, .lang = "zh"};
    for (int i = 0; i < 8; i++) snprintf(cat.app[i].slug, sizeof(cat.app[i].slug), "listed-%d", i);
    const yk_apps_slot_t inst[] = {{"glow-ornament", 100}};  // in a slot, not listed: shown
    const char *const kept[] = {"listed-6", "card-a", "listed-2", "card-b", "card-c"};  // the card's 14, say: three past 8
    yk_more_item_t out[YK_MORE_MAX];
    int n = yk_more_pick(inst, 1, kept, 5, &cat, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 9);  // the slot's, then all 8 listed (two of them downloaded)
    CHECK(at(out, n, "glow-ornament") == 0 && out[0].where == YK_MORE_SLOT);
    CHECK(at(out, n, "listed-6") == 1 && out[1].where == YK_MORE_CACHE);
    CHECK(at(out, n, "listed-2") == 2 && out[2].where == YK_MORE_CACHE);
    CHECK(at(out, n, "card-a") < 0 && at(out, n, "card-b") < 0 && at(out, n, "card-c") < 0);
    for (int i = 3; i < n; i++) CHECK(out[i].where == YK_MORE_CLOUD);
    // An empty catalog (fetched, nothing in it) is a list too: only the slot's
    yk_catalog_t none = {.count = 0, .lang = "zh"};
    n = yk_more_pick(inst, 1, kept, 5, &none, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 1 && !strcmp(out[0].slug, "glow-ornament"));
    // No catalog (no network since the start, never fetched): what is on the device, the card's too, as before
    n = yk_more_pick(inst, 1, kept, 5, NULL, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 6 && at(out, n, "card-a") >= 0 && at(out, n, "card-c") >= 0 && out[at(out, n, "card-b")].where == YK_MORE_CACHE);
    // The list comes (no network, then the fetch): what is shown follows it, no empty place, nothing twice, the slot's
    // first both times; the card's past the 8 go, the listed ones stay as downloaded
    for (int round = 0; round < 2; round++) {
        n = yk_more_pick(inst, 1, kept, 5, round ? &cat : NULL, NULL, 0, out, YK_MORE_MAX);
        CHECK(n == (round ? 9 : 6) && !strcmp(out[0].slug, "glow-ornament") && out[0].where == YK_MORE_SLOT);
        for (int i = 0; i < n; i++) {
            CHECK(out[i].slug && out[i].slug[0]);
            for (int k = 0; k < i; k++) CHECK(strcmp(out[i].slug, out[k].slug));
        }
        CHECK(at(out, n, "listed-6") >= 0 && out[at(out, n, "listed-6")].where == YK_MORE_CACHE);
        CHECK((at(out, n, "card-a") >= 0) == !round);
    }
}

/** Where `slug` is in out[0..n), -1 when it is not. */
static int at(const yk_more_item_t *out, int n, const char *slug) {
    for (int i = 0; i < n; i++)
        if (!strcmp(out[i].slug, slug)) return i;
    return -1;
}

/** B-038 (Yay 0.3.3): a planned app out now is offered only while there is no list; once Yay has one, only what it lists
 *  (an app it does not list cannot be installed from the page). Coming soon always; one in a slot always; one in the
 *  package cache only when listed, since 0.3.3 (【定案 21:48】, test_pick_kept). */
static void test_pick_listed(void) {
    // A list without the two (the China list, say): language-buddy and translator only.
    yk_catalog_t cat = {.count = 2, .lang = "zh"};
    strcpy(cat.app[0].slug, "language-buddy"), strcpy(cat.app[0].name, "口语陪练");
    strcpy(cat.app[1].slug, "translator"), strcpy(cat.app[1].name, "面对面翻译");
    const yk_more_item_t planned[] = {
        {.slug = "party-play", .name = "聚会玩", .where = YK_MORE_CLOUD},
        {.slug = "breathe", .name = "呼吸之间", .where = YK_MORE_CLOUD},
        {.slug = "homework-buddy", .name = "作业伙伴", .where = YK_MORE_SOON},
        {.slug = "translator", .name = "面对面翻译", .where = YK_MORE_SOON},
    };
    yk_more_item_t out[YK_MORE_MAX];

    // 1. The list is there and does not have them: not offered (tapped, the install would say NOT_IN_STORE).
    int n = yk_more_pick(NULL, 0, NULL, 0, &cat, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 3);
    CHECK(at(out, n, "party-play") < 0 && at(out, n, "breathe") < 0);
    CHECK(at(out, n, "language-buddy") == 0 && out[0].where == YK_MORE_CLOUD);
    CHECK(at(out, n, "translator") == 1 && out[1].where == YK_MORE_CLOUD);  // listed: the list's, once
    CHECK(at(out, n, "homework-buddy") == 2 && out[2].where == YK_MORE_SOON);  // coming soon: shown, as before
    // An empty list is a list too: the two are not offered; coming soon still is.
    const yk_catalog_t none = {.count = 0, .lang = "zh"};
    n = yk_more_pick(NULL, 0, NULL, 0, &none, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 2 && at(out, n, "party-play") < 0 && at(out, n, "breathe") < 0);
    CHECK(at(out, n, "homework-buddy") == 0 && at(out, n, "translator") == 1 && out[1].where == YK_MORE_SOON);

    // 2. No list yet (a new device, no network, the catalog not read): offered as before, or the page is empty.
    n = yk_more_pick(NULL, 0, NULL, 0, NULL, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 4);
    CHECK(at(out, n, "party-play") == 0 && out[0].where == YK_MORE_CLOUD && !strcmp(out[0].name, "聚会玩"));
    CHECK(at(out, n, "breathe") == 1 && out[1].where == YK_MORE_CLOUD);
    CHECK(at(out, n, "homework-buddy") == 2 && out[2].where == YK_MORE_SOON);

    // 3. In a slot, whatever the list says: Party Play shown as such. In the package cache only what the list has, since
    //    0.3.3 (【定案 21:48】: the card keeps more than the store's 8): Breathe, not in it, is not on the page.
    const yk_apps_slot_t inst[] = {{"party-play", 100}};
    const char *const cached[] = {"breathe"};
    n = yk_more_pick(inst, 1, cached, 1, &cat, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 4);
    CHECK(at(out, n, "party-play") == 0 && out[0].where == YK_MORE_SLOT);
    CHECK(at(out, n, "breathe") < 0);
    CHECK(at(out, n, "homework-buddy") == 3 && out[3].where == YK_MORE_SOON);
    // ... and without a list, both on the device as such.
    n = yk_more_pick(inst, 1, cached, 1, NULL, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 4 && out[0].where == YK_MORE_SLOT && out[1].where == YK_MORE_CACHE);

    // The list has one of them: that one from the list (its name), the other left out.
    strcpy(cat.app[2].slug, "breathe"), strcpy(cat.app[2].name, "呼吸之间 · 新");
    cat.count = 3;
    n = yk_more_pick(NULL, 0, NULL, 0, &cat, planned, 4, out, YK_MORE_MAX);
    CHECK(n == 4 && at(out, n, "party-play") < 0);
    const int b = at(out, n, "breathe");
    CHECK(b == 2 && out[b].where == YK_MORE_CLOUD && !strcmp(out[b].name, "呼吸之间 · 新"));
}

/** Yay 0.1.4's delivery 2.3: how long, or the size, for one to download. */
static void test_state_line(void) {
    char out[96], fit[96];
    // The rounding table at each edge, both languages.
    static const struct {
        int s;
        const char *zh, *en;
    } ETA[] = {{1, "约 10 秒", "~10 s"},          {10, "约 10 秒", "~10 s"},         {11, "约 20 秒", "~20 s"},
               {20, "约 20 秒", "~20 s"},         {21, "约 30 秒", "~30 s"},         {36, "约 40 秒", "~40 s"},
               {50, "约 50 秒", "~50 s"},         {55, "约 50 秒", "~50 s"},         {56, "约 1 分钟", "~1 min"},
               {89, "约 1 分钟", "~1 min"},       {90, "约 2 分钟", "~2 min"},       {149, "约 2 分钟", "~2 min"},
               {150, "约 3 分钟", "~3 min"},      {569, "约 9 分钟", "~9 min"},      {570, "10 分钟以上", "10+ min"},
               {7200, "10 分钟以上", "10+ min"}};
    for (size_t i = 0; i < sizeof(ETA) / sizeof(ETA[0]); i++) {
        CHECK(!strcmp(yk_more_eta_text(ETA[i].s, false, out, sizeof(out)), ETA[i].zh));
        CHECK(!strcmp(yk_more_eta_text(ETA[i].s, true, out, sizeof(out)), ETA[i].en));
    }
    // Sizes by 1000: whole KB under 1 MB, one decimal from there.
    CHECK(!strcmp(yk_more_size_text(860000, out, sizeof(out)), "860 KB"));
    CHECK(!strcmp(yk_more_size_text(860499, out, sizeof(out)), "860 KB"));
    CHECK(!strcmp(yk_more_size_text(200, out, sizeof(out)), "1 KB"));
    CHECK(!strcmp(yk_more_size_text(999499, out, sizeof(out)), "999 KB"));
    CHECK(!strcmp(yk_more_size_text(999500, out, sizeof(out)), "1.0 MB"));
    CHECK(!strcmp(yk_more_size_text(3100000, out, sizeof(out)), "3.1 MB"));
    CHECK(!strcmp(yk_more_size_text(3149999, out, sizeof(out)), "3.1 MB"));
    CHECK(!strcmp(yk_more_size_text(3150000, out, sizeof(out)), "3.2 MB"));
    // The whole line: measured, only the size, neither; a preview's.
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 36, false, out, sizeof(out)), "约 40 秒"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 36, true, out, sizeof(out)), "~40 s"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 0, false, out, sizeof(out)), "要等一会儿 · 3.1 MB"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 0, true, out, sizeof(out)), "Takes a moment · 3.1 MB"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 860000, 0, false, out, sizeof(out)), "要等一会儿 · 860 KB"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 0, 0, false, out, sizeof(out)), "要等一会儿"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, false, 0, 0, true, out, sizeof(out)), "Takes a moment"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, true, 3100000, 36, false, out, sizeof(out)), "约 40 秒"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, true, 3100000, 36, true, out, sizeof(out)), "~40 s"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, true, 3100000, 0, false, out, sizeof(out)), "要等一会儿 · 3.1 MB"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, true, 3100000, 0, true, out, sizeof(out)), "Takes a moment · 3.1 MB"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CLOUD, false, true, 0, 0, false, out, sizeof(out)), "要等一会儿"));
    // Recommended (第 5 份, 更多页四圈 2.1 ④): 推荐 · and the estimate; not measured, 推荐 · 要等一会儿 (no size)
    CHECK(!strcmp(yk_more_recommended_line(36, false, out, sizeof(out)), "推荐 · 约 40 秒"));
    CHECK(!strcmp(yk_more_recommended_line(36, true, out, sizeof(out)), "Suggested · ~40 s"));
    CHECK(!strcmp(yk_more_recommended_line(75, false, out, sizeof(out)), "推荐 · 约 1 分钟"));
    CHECK(!strcmp(yk_more_recommended_line(0, false, out, sizeof(out)), "推荐 · 要等一会儿"));
    CHECK(!strcmp(yk_more_recommended_line(0, true, out, sizeof(out)), "Suggested · Takes a bit"));
    CHECK(!strcmp(yk_more_recommended_line(-1, false, out, sizeof(out)), "推荐 · 要等一会儿"));
    CHECK(yk_more_recommended_line(36, false, out, 0) == out);
    // In the package cache (Yay 0.1.5's delivery 3): the copying's seconds, nothing of the network
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 3100000, 10, false, out, sizeof(out)), "约 10 秒"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 3100000, 10, true, out, sizeof(out)), "~10 s"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 2300000, 18, false, out, sizeof(out)), "约 20 秒"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 2300000, 18, true, out, sizeof(out)), "~20 s"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, true, 2300000, 18, false, out, sizeof(out)), "约 20 秒"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, true, 2300000, 18, true, out, sizeof(out)), "~20 s"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 0, 0, false, out, sizeof(out)), "很快"));  // no size
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 0, 0, true, out, sizeof(out)), "Quick"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, true, 0, 0, false, out, sizeof(out)), "很快"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, true, 0, 0, true, out, sizeof(out)), "Quick"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, true, false, 2300000, 18, false, out, sizeof(out)), "正在用"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, true, 3100000, 570, false, out, sizeof(out)), "10 分钟以上"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_CACHE, false, false, 3100000, 570, false, out, sizeof(out)), "10 分钟以上"));
    // Not to download nor downloaded: as before, whatever the size and estimate.
    CHECK(!strcmp(yk_more_state_line(YK_MORE_SLOT, false, false, 3100000, 36, false, out, sizeof(out)), "已装好 · 点一下打开"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_SLOT, true, false, 0, 0, false, out, sizeof(out)), "正在用"));
    CHECK(!strcmp(yk_more_state_line(YK_MORE_SOON, false, false, 3100000, 36, false, out, sizeof(out)), "即将推出"));
    // Every one fits the line (222 px at 16); a preview's is word for word another's, and never says it is one.
    const int state_room = yk_more_line_room(YK_MORE_STATE_Y, 30);
    static const uint32_t BYTES[] = {0, 1, 860000, 999499, 999500, 3100000, 3500000, 9999999};  // a slot holds 3.5 MB: one figure before the point
    static const int SECS[] = {0, 1, 10, 11, 36, 55, 56, 89, 90, 569, 570, 100000};
    int widest = 0;
    YK_EACH_LANG(en)
        for (int w = 0; w <= YK_MORE_SOON; w++)
            for (int pv = 0; pv < 2; pv++)
                for (size_t b = 0; b < sizeof(BYTES) / sizeof(BYTES[0]); b++)
                    for (size_t e = 0; e < sizeof(SECS) / sizeof(SECS[0]); e++) {
                        yk_more_state_line((yk_more_where_t)w, false, pv, BYTES[b], BYTES[b] ? SECS[e] : 0, en, out,
                                           sizeof(out));
                        char stable[96];
                        yk_more_state_line((yk_more_where_t)w, false, false, BYTES[b], BYTES[b] ? SECS[e] : 0, en, stable,
                                           sizeof(stable));
                        CHECK(!strcmp(out, stable) && !strstr(out, "预览") && !strstr(out, "Preview"));
                        const int px = yk_text_fit(out, width_at, (void *)(intptr_t)22, 1000, fit, sizeof(fit));
                        CHECK(out[0] && px <= state_room);
                        if (px > state_room) printf("  too wide: %s (%d)\n", out, px);
                        if (px > widest) widest = px;
                    }
    printf("  state line: widest %d of %d px\n", widest, state_room);
    // Too small a buffer is cut, never overrun; none at all is left alone.
    char tiny[8] = "xxxxxxx";
    yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 36, false, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny));
    CHECK(yk_more_state_line(YK_MORE_CLOUD, false, false, 3100000, 36, false, tiny, 0) == tiny);
}

/** The icons' four sizes (#531 4): the same picture, its ink kept (area) and its edges where they were. */
static void test_icon_scale(void) {
    // Eight sizes since autofocus; at rest 84, 67, 51, 39 in discs of 116, 80, 60, 46 (0.1.18): disc x 64 / 76, but the
    // 64 x 64 never drawn bigger than 84 (1.31 times, as before).
    CHECK(yk_more_icon_px(0) == 84 && yk_more_icon_px(2) == 67 && yk_more_icon_px(4) == 51 && yk_more_icon_px(7) == 39);
    CHECK(yk_more_icon_px(1) == 83 && yk_more_icon_px(3) == 59 && yk_more_icon_px(5) == 46 && yk_more_icon_px(6) == 42);
    CHECK(yk_more_icon_px(-1) == 84 && yk_more_icon_px(9) == 39);
    for (int g = 1; g < YK_MORE_GLYPHS; g++) CHECK(yk_more_icon_px(g) < yk_more_icon_px(g - 1));
    static uint8_t src[64 * 64], dst[YK_MORE_ICON_MAX * YK_MORE_ICON_MAX];
    static float tmp[YK_MORE_ICON_TMP];
    const int sizes[] = {84, 67, 51, 39, 64, 1, 83};
    for (size_t k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
        const int n = sizes[k];
        memset(src, 255, sizeof(src));  // all ink: all ink
        yk_more_icon_scale(src, n, dst, tmp);
        int lo = 255;
        for (int i = 0; i < n * n; i++) lo = dst[i] < lo ? dst[i] : lo;
        CHECK(lo == 255);
        memset(src, 0, sizeof(src));  // none: none
        yk_more_icon_scale(src, n, dst, tmp);
        int hi = 0;
        for (int i = 0; i < n * n; i++) hi = dst[i] > hi ? dst[i] : hi;
        CHECK(hi == 0);
    }
    // A disc of radius 24: its share of the square stays (within 1 %) at every size, and its middle stays full
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            const float dx = x + 0.5f - 32, dy = y + 0.5f - 32;
            src[y * 64 + x] = dx * dx + dy * dy <= 24 * 24 ? 255 : 0;
        }
    double share64 = 0;
    for (int i = 0; i < 64 * 64; i++) share64 += src[i];
    share64 /= 64.0 * 64 * 255;
    for (int g = 0; g < YK_MORE_GLYPHS; g++) {
        const int n = yk_more_icon_px(g);
        yk_more_icon_scale(src, n, dst, tmp);
        double share = 0;
        for (int i = 0; i < n * n; i++) share += dst[i];
        share /= (double)n * n * 255;
        CHECK(fabs(share - share64) < 0.01);
        CHECK(dst[(n / 2) * n + n / 2] == 255 && dst[0] == 0 && dst[n * n - 1] == 0);
        // symmetric left to right
        int asym = 0;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n / 2; x++) {
                const int d = dst[y * n + x] - dst[y * n + n - 1 - x];
                asym = d > asym ? d : -d > asym ? -d : asym;
            }
        CHECK(asym <= 1);
    }
    // The left half inked: halved where it falls between pixels (34: 64 / 34 per pixel, the edge at 17)
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) src[y * 64 + x] = x < 32 ? 255 : 0;
    yk_more_icon_scale(src, 34, dst, tmp);
    CHECK(dst[5 * 34 + 16] == 255 && dst[5 * 34 + 17] == 0);
    yk_more_icon_scale(src, 45, dst, tmp);
    CHECK(dst[5 * 45 + 21] == 255 && dst[5 * 45 + 22] > 100 && dst[5 * 45 + 22] < 155 && dst[5 * 45 + 23] == 0);
}
/** A tap on 「我的应用」 (0.1.18, dev doc 4.8): down and up on the same app, the finger still, not held. The page keeps
 *  its press in a yk_tap with yk_more_hit()'s numbers. */
static bool tap_on(int n, int x0, int y0, int x1, int y1, uint32_t held_ms) {
    yk_tap_t t = {0};
    yk_tap_press(&t, yk_more_hit(n, 0, 0, 0, x0, y0), x0, y0, 1000);
    yk_tap_move(&t, x1, y1);
    return yk_tap_release(&t, yk_more_hit(n, 0, 0, 0, x1, y1), x1, y1, 1000 + held_ms);
}

static void test_tap(void) {
    const int n = 30;
    CHECK(tap_on(n, 233, 270, 233 + 4, 270 - 3, 120));     // the middle one
    CHECK(tap_on(n, 233 + 96, 270, 233 + 96, 270, 120));    // the one right of it
    // Near where two meet: down on the middle one's edge, up on the next one's, a few px over: none.
    CHECK(yk_more_hit(n, 0, 0, 0, 233 + 55, 270) == 0 && yk_more_hit(n, 0, 0, 0, 233 + 59, 270) == 1);
    CHECK(!tap_on(n, 233 + 55, 270, 233 + 59, 270, 120));
    CHECK(!tap_on(n, 233 + 59, 270, 233 + 55, 270, 120));
    // Down on the paper, up on an app; down on an app, up on the paper: none.
    CHECK(yk_more_hit(n, 0, 0, 0, 233, 270 + 62) == -1 && yk_more_hit(n, 0, 0, 0, 233, 270 + 54) == 0);
    CHECK(!tap_on(n, 233, 270 + 62, 233, 270 + 54, 120));
    CHECK(!tap_on(n, 233 + 96, 270, 233 + 96, 110, 120));
    // Held: none.
    CHECK(!tap_on(n, 233, 270, 233, 270, YK_TAP_HOLD_MS));
}

/** The two lines' fade (0.1.18): a new name in from nothing over YK_MORE_FADE_MS, dimmed while a finger drags. */
static void test_fade(void) {
    CHECK(yk_more_fade(0, 255, YK_MORE_FADE_MS) == 255 && yk_more_fade(0, 255, 10 * YK_MORE_FADE_MS) == 255);
    const uint8_t half = yk_more_fade(0, 255, YK_MORE_FADE_MS / 2);
    CHECK(half >= 126 && half <= 130);
    CHECK(yk_more_fade(0, 255, 0) == 0 && yk_more_fade(9, 255, -5) == 9 && yk_more_fade(140, 140, 50) == 140);
    // A frame (16 ms) at a time: there in 200 ms, never past, never back.
    uint8_t v = 0, last = 0;
    int frames = 0;
    while (v != 255 && frames < 100) {
        v = yk_more_fade(v, 255, 16);
        CHECK(v >= last);
        last = v, frames++;
    }
    CHECK(v == 255 && frames == (YK_MORE_FADE_MS + 15) / 16);
    // A drag dims them (down, never under the target); let go, back up.
    v = yk_more_fade(255, YK_MORE_DRAG_NAME_OPA, 16);
    CHECK(v < 255 && v > YK_MORE_DRAG_NAME_OPA);
    CHECK(yk_more_fade(150, YK_MORE_DRAG_NAME_OPA, 100) == YK_MORE_DRAG_NAME_OPA);
    CHECK(yk_more_fade(YK_MORE_DRAG_STATE_OPA, 255, YK_MORE_FADE_MS) == 255);
    CHECK(YK_MORE_DRAG_NAME_OPA == 140 && YK_MORE_DRAG_STATE_OPA == 102);  // 55 %, 40 % (the interaction draft)
}

/** Yay 0.3.4: the page from the store's whole list (yk_more_pick_list), in colour or not, its pictures' room. */
static void test_pick_list(void) {
    static const uint8_t col[YK_MORE_ICON_RGB565A8_BYTES], a8[64 * 64];
    const yk_more_item_t list[] = {
        {.slug = "breathe", .name = "呼吸之间", .where = YK_MORE_CLOUD, .icon = a8, .icon_rgb565a8 = col},
        {.slug = "party-play", .name = "聚会玩", .where = YK_MORE_CLOUD, .preview = true},
        {.slug = "owned-1", .name = "拿过的", .where = YK_MORE_CLOUD},
        {.slug = "rec-1", .name = "推荐的", .where = YK_MORE_CLOUD},
        {.slug = "rest-1", .name = "其余的", .where = YK_MORE_CLOUD},
        {.slug = "yay", .name = "Yay", .where = YK_MORE_CLOUD},
        {.slug = "breathe", .name = "again", .where = YK_MORE_CLOUD},
    };
    const yk_apps_slot_t inst[] = {{"breathe", 100}, {"translator", 200}};
    const char *const cached[] = {"card-app", "party-play", "+more", ""};
    yk_more_item_t out[YK_MORE_MAX];
    // From the middle out: in a slot (used last first), downloaded, then the list's others in its order. card-app, on
    // the card but not in the list, is left out (统管 12-08, rc3: as yk_more_pick since 0.3.3); a slot's always comes.
    int n = yk_more_pick_list(inst, 2, cached, 4, list, 7, out, YK_MORE_MAX);
    CHECK(n == 6);
    CHECK(!strcmp(out[0].slug, "translator") && out[0].where == YK_MORE_SLOT && !out[0].name);  // not in the list
    CHECK(!strcmp(out[1].slug, "breathe") && out[1].where == YK_MORE_SLOT && !strcmp(out[1].name, "呼吸之间") &&
          out[1].icon_rgb565a8 == col && out[1].icon == a8);  // the list's item, where it is on the device
    CHECK(!strcmp(out[2].slug, "party-play") && out[2].where == YK_MORE_CACHE && out[2].preview);
    CHECK(!strcmp(out[3].slug, "owned-1") && out[3].where == YK_MORE_CLOUD && !strcmp(out[4].slug, "rec-1") &&
          !strcmp(out[5].slug, "rest-1"));  // Yay and a repeat left out
    CHECK(at(out, n, "card-app") < 0);
    for (int i = 0; i < n; i++) CHECK(out[i].where != YK_MORE_SOON && !out[i].current);
    // `recommended` (第 5 份) only while to download: one the list recommends that is on the device says where it is
    {
        yk_more_item_t rec[] = {{.slug = "breathe", .where = YK_MORE_CLOUD, .recommended = true},
                                {.slug = "card-app", .where = YK_MORE_CLOUD, .recommended = true},
                                {.slug = "rec-1", .where = YK_MORE_CLOUD, .recommended = true},
                                {.slug = "rest-1", .where = YK_MORE_CLOUD}};
        yk_more_item_t got[YK_MORE_MAX];
        // party-play, downloaded but not in this list, is left out (rc3)
        CHECK(yk_more_pick_list(inst, 2, cached, 4, rec, 4, got, YK_MORE_MAX) == 5);
        CHECK(!strcmp(got[1].slug, "breathe") && got[1].where == YK_MORE_SLOT && !got[1].recommended);
        CHECK(!strcmp(got[2].slug, "card-app") && got[2].where == YK_MORE_CACHE && !got[2].recommended);
        CHECK(!strcmp(got[3].slug, "rec-1") && got[3].where == YK_MORE_CLOUD && got[3].recommended);
        CHECK(!strcmp(got[4].slug, "rest-1") && !got[4].recommended);
    }
    // No list (none fetched this start): the device's only, all of them (card-app too)
    n = yk_more_pick_list(inst, 2, cached, 4, NULL, 0, out, YK_MORE_MAX);
    CHECK(n == 4 && out[2].where == YK_MORE_CACHE && !strcmp(out[2].slug, "card-app") && !out[2].name);
    CHECK(out[3].where == YK_MORE_CACHE && !strcmp(out[3].slug, "party-play") && !out[3].name);
    CHECK(yk_more_pick_list(NULL, 0, NULL, 0, NULL, 0, out, YK_MORE_MAX) == 0);
    // An empty list is a list too (fetched, nothing for this owner): the slots' only, nothing from the card
    {
        static const yk_more_item_t empty[1];
        n = yk_more_pick_list(inst, 2, cached, 4, empty, 0, out, YK_MORE_MAX);
        CHECK(n == 2 && out[0].where == YK_MORE_SLOT && out[1].where == YK_MORE_SLOT);
    }
    // The China account (12-08): its list of 3, seven on the card. Only the listed one of those, once, where it is.
    {
        const yk_more_item_t cn[] = {{.slug = "language-buddy", .name = "口语陪练", .where = YK_MORE_CLOUD},
                                     {.slug = "translator", .name = "面对面翻译", .where = YK_MORE_CLOUD},
                                     {.slug = "recording-card", .name = "录音卡", .where = YK_MORE_CLOUD}};
        const char *const card[] = {"selfie", "with-you", "night-light", "recording-card", "muyu", "pomodoro", "breathe"};
        const yk_apps_slot_t one[] = {{"breathe", 100}};
        n = yk_more_pick_list(one, 1, card, 7, cn, 3, out, YK_MORE_MAX);
        CHECK(n == 4);
        CHECK(!strcmp(out[0].slug, "breathe") && out[0].where == YK_MORE_SLOT);  // in a slot: whatever the list says
        CHECK(!strcmp(out[1].slug, "recording-card") && out[1].where == YK_MORE_CACHE && !strcmp(out[1].name, "录音卡"));
        CHECK(!strcmp(out[2].slug, "language-buddy") && out[2].where == YK_MORE_CLOUD);
        CHECK(!strcmp(out[3].slug, "translator") && out[3].where == YK_MORE_CLOUD);
        for (int i = 0; i < 7; i++) CHECK(!strcmp(card[i], "breathe") || !strcmp(card[i], "recording-card") || at(out, n, card[i]) < 0);
    }
    // At most max, and YK_MORE_MAX; 30 from the list
    CHECK(yk_more_pick_list(inst, 2, cached, 4, list, 7, out, 3) == 3 && !strcmp(out[2].slug, "party-play"));
    static yk_more_item_t many[40];
    static char slugs[40][12];
    for (int i = 0; i < 40; i++) snprintf(slugs[i], sizeof(slugs[i]), "app-%d", i), many[i] = (yk_more_item_t){.slug = slugs[i]};
    CHECK(yk_more_pick_list(NULL, 0, NULL, 0, many, 30, out, YK_MORE_MAX) == 30 && !strcmp(out[29].slug, "app-29"));
    CHECK(yk_more_pick_list(NULL, 0, NULL, 0, many, 40, out, 100) == 40);

    // In colour as soon as one is (0.3.10, 用户 12-24): one without its colour one keeps none of the others from theirs,
    // whatever it has: nothing, an icon for a page in one colour alone (icon_builtin), its own in one colour
    yk_more_item_t it[3] = {{.slug = "a", .icon = a8, .icon_rgb565a8 = col}, {.slug = "b"}, {.slug = "c", .icon_rgb565a8 = col}};
    CHECK(yk_more_items_colour(it, 3));
    it[1].icon = a8;
    CHECK(yk_more_items_colour(it, 3));
    it[1].icon_builtin = true;  // 作业伙伴, taken off the store: list or no list
    CHECK(yk_more_items_colour(it, 3));
    it[0].icon_rgb565a8 = NULL;
    CHECK(yk_more_items_colour(it, 3) && !yk_more_items_colour(it, 2));  // one is enough, wherever it is
    it[2].icon_rgb565a8 = NULL;
    CHECK(!yk_more_items_colour(it, 3) && !yk_more_items_colour(NULL, 0) && !yk_more_items_colour(NULL, 3));  // none

    // Room: under the budget, and PSRAM keeps what is to be left free (1 MB; the caller's: yk_more_psram_floor)
    CHECK(YK_MORE_ICONS_BUDGET + 96u * 1024u <= 1024u * 1024u);  // the page's and Yay's 8 converted: 1 MB at most
    const size_t floors[] = {YK_MORE_PSRAM_FLOOR, 512u * 1024u};
    for (int i = 0; i < 2; i++) {
        const size_t f = floors[i];
        CHECK(yk_more_icon_room(0, 21168, f + 21168, f) && !yk_more_icon_room(0, 21168, f + 21167, f));
        CHECK(yk_more_icon_room(YK_MORE_ICONS_BUDGET - 100, 100, 8u << 20, f));
        CHECK(!yk_more_icon_room(YK_MORE_ICONS_BUDGET - 99, 100, 8u << 20, f));  // the budget the same whatever is left free
    }
}

/** Yay 0.3.4: an icon in colour scaled as A8 ones are, premultiplied (no dark fringe), its alpha as A8's scaling. */
static void test_icon_scale_colour(void) {
    static uint8_t src[YK_MORE_ICON_RGB565A8_BYTES], dst[YK_MORE_ICON_MAX * YK_MORE_ICON_MAX * 3], planes[YK_MORE_COLOR_PLANES];
    static uint8_t a8[64 * 64], a8_out[YK_MORE_ICON_MAX * YK_MORE_ICON_MAX];
    static float tmp[YK_MORE_ICON_TMP];
    // A coral disc (#DF795D: 0xDBCB) on nothing, white (0xFFFF) where it is clear: the white must not bleed in
    for (int p = 0; p < 64 * 64; p++) {
        const int x = p % 64, y = p / 64, dx = x - 32, dy = y - 32;
        const bool in = dx * dx + dy * dy < 28 * 28;
        const uint16_t v = in ? 0xDBCB : 0xFFFF;
        src[2 * p] = (uint8_t)v, src[2 * p + 1] = (uint8_t)(v >> 8);
        src[2 * 4096 + p] = a8[p] = in ? 255 : 0;
    }
    const int sizes[] = {84, 67, 51, 39, 64};
    for (size_t k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
        const int n = sizes[k];
        yk_more_icon_scale_rgb565a8(src, n, dst, tmp, planes);
        yk_more_icon_scale(a8, n, a8_out, tmp);
        int same_alpha = 1, coral = 1, lit = 0;
        for (int p = 0; p < n * n; p++) {
            const uint8_t a = dst[2 * n * n + p];
            if (abs((int)a - (int)a8_out[p]) > 1) same_alpha = 0;
            if (!a) continue;
            lit++;
            const unsigned v = dst[2 * p] | (unsigned)dst[2 * p + 1] << 8;
            const int r = (int)((v >> 11) & 31), g = (int)((v >> 5) & 63), b = (int)(v & 31);
            if (a >= 16 && (abs(r - 27) > 1 || abs(g - 30) > 2 || abs(b - 11) > 1)) coral = 0;  // 0xDBCB: 27, 30, 11
        }
        CHECK(same_alpha && coral && lit > n * n / 3);
        CHECK(dst[2 * n * n] == 0 && dst[0] == 0 && dst[1] == 0);  // a clear corner: nothing, not white
    }
    // Out of range: nothing written
    memset(dst, 0x5A, 16);
    yk_more_icon_scale_rgb565a8(src, 0, dst, tmp, planes);
    yk_more_icon_scale_rgb565a8(src, YK_MORE_ICON_MAX + 1, dst, tmp, planes);
    CHECK(dst[0] == 0x5A && dst[15] == 0x5A);
}

/** Yay 0.3.4 (固件总策划 12-03): the far sizes' icons composited onto their discs ahead, exactly as they were drawn. */
static void test_tile(void) {
    CHECK(!yk_more_class_tile(0) && !yk_more_class_tile(2) && yk_more_class_tile(3) && yk_more_class_tile(7) &&
          !yk_more_class_tile(8) && !yk_more_class_tile(-1));
    CHECK(yk_more_class_opa(0) == 255 && yk_more_class_opa(2) == 255 && yk_more_class_opa(3) == 255);
    CHECK(yk_more_class_opa(7) == YK_MORE_DIM_OPA);  // two steps away and farther
    const int o4 = yk_more_class_opa(4);  // two rows away (sqrt 3 steps): on the way down to 55 %
    CHECK(o4 > YK_MORE_DIM_OPA && o4 < 255 && o4 == yk_more_opa(YK_MORE_STEP * 1.7320508f) &&
          abs(o4 - (int)yk_more_opa(YK_MORE_STEP * 1.7320508f)) <= 1);
    for (int c = 1; c < YK_MORE_GLYPHS; c++) CHECK(yk_more_class_opa(c) <= yk_more_class_opa(c - 1));
    CHECK(yk_more_class_opa(4) == 208 && yk_more_class_opa(5) == 182 && yk_more_class_opa(6) == 155);  // each its own
    // Borrowed (BOSS-2 12-03 on #3486): one composited onto another size's disc only onto a disc as dark, not lit
    for (int m = 0; m < YK_MORE_GLYPHS; m++)
        for (int w = 0; w < YK_MORE_GLYPHS; w++) {
            const bool same = yk_more_class_opa(m) == yk_more_class_opa(w);
            CHECK(yk_more_tile_fits(m, w, 0) == same && yk_more_tile_fits(m, w, YK_MORE_LIT_MIN) == same);
            CHECK(!yk_more_tile_fits(m, w, 0.03f) && !yk_more_tile_fits(m, w, 1));  // lit: a lighter disc
        }
    CHECK(yk_more_tile_fits(3, 0, 0) && yk_more_tile_fits(3, 2, 0));  // full onto full
    CHECK(!yk_more_tile_fits(7, 3, 0) && !yk_more_tile_fits(3, 7, 0) && !yk_more_tile_fits(7, 0, 0));  // 55 % vs full
    CHECK(!yk_more_tile_fits(3, 0, 0.5f));  // full onto the lit one in the middle
    CHECK(!yk_more_tile_fits(5, 6, 0) && !yk_more_tile_fits(7, 6, 0));  // the far ones: each a shade of its own
    CHECK(!yk_more_tile_fits(-1, 3, 0) && !yk_more_tile_fits(3, YK_MORE_GLYPHS, 0));
    // Which size's icon: own first; the nearest that draws right, the smaller-numbered first; none: -1
    const unsigned near = 0x7, far = 0xF8;  // made: the near sizes drawn over the disc, the far composited
    CHECK(yk_more_pick_size(1, 0, near, 0) == 1 && yk_more_pick_size(5, 0, 0xFF, far) == 5);  // its own
    CHECK(yk_more_pick_size(1, 0, 0x5, 0) == 0);  // 0 and 2 made: the smaller-numbered
    CHECK(yk_more_pick_size(1, 0, 1u << 3, far) == 3 && yk_more_pick_size(1, 0.5f, 1u << 3, far) == -1);  // lit: not 3's
    CHECK(yk_more_pick_size(6, 0, (1u << 5) | (1u << 7), far) == -1);  // the far ones' squares (the case seen)
    CHECK(yk_more_pick_size(6, 0, (1u << 5) | (1u << 7) | (1u << 6), far) == 6);
    CHECK(yk_more_pick_size(4, 0, near | (1u << 3), far) == -1);  // 2 two sizes off, 3 a full disc's
    CHECK(yk_more_pick_size(3, 0, near, 0) == 2 && yk_more_pick_size(4, 0, 1u << 3, 0) == 3);  // drawn over: a size off
    CHECK(yk_more_pick_size(5, 0, 1u << 3, 0) == -1);  // two off
    CHECK(yk_more_pick_size(0, 0, 0, 0) == -1 && yk_more_pick_size(-1, 0, 0xFF, 0) == -1 &&
          yk_more_pick_size(YK_MORE_GLYPHS, 0, 0xFF, 0) == -1);
    // A 4 x 4 icon: clear, opaque coral, half, a little; the box (1, 1, 3, 3) of it
    enum { N = 4 };
    uint8_t src[N * N * 3];
    const uint16_t coral = 0xDBCB, panel = 0x31A5, paper = 0x10E3;
    const uint8_t a[N * N] = {0, 0, 0, 0, 0, 255, 128, 0, 0, 10, 255, 0, 0, 0, 0, 0};
    for (int p = 0; p < N * N; p++) src[2 * p] = (uint8_t)coral, src[2 * p + 1] = coral >> 8, src[2 * N * N + p] = a[p];
    uint16_t out[3 * 3];
    // Full (near the middle, installed): the disc as it is, the icon over it at its alpha
    yk_more_tile_rgb565(src, N, 1, 1, 3, 3, panel, paper, 255, 255, (uint8_t *)out, 3 * 2);
    CHECK(out[0] == coral && out[1] == yk_more_blend565(coral, panel, 128) && out[2] == panel);
    CHECK(out[3] == yk_more_blend565(coral, panel, 10) && out[4] == coral && out[8] == panel);
    // Far (55 %), to download (42 %): the disc over the paper, the icon at alpha x opa x 42 %, rounded as the page does
    const uint8_t o = YK_MORE_DIM_OPA;
    const uint16_t disc = yk_more_blend565(panel, paper, o);
    const uint32_t eff = o * YK_MORE_CLOUD_OPA / 255;
    yk_more_tile_rgb565(src, N, 1, 1, 3, 3, panel, paper, o, YK_MORE_CLOUD_OPA, (uint8_t *)out, 3 * 2);
    CHECK(out[2] == disc && out[8] == disc);
    CHECK(out[0] == yk_more_blend565(coral, disc, (255 * eff + 128) >> 8));
    CHECK(out[1] == yk_more_blend565(coral, disc, (128 * eff + 128) >> 8));
    CHECK(out[3] == yk_more_blend565(coral, disc, (10 * eff + 128) >> 8));
    // Installed far away: no 42 %
    yk_more_tile_rgb565(src, N, 1, 1, 3, 3, panel, paper, o, 255, (uint8_t *)out, 3 * 2);
    CHECK(out[0] == yk_more_blend565(coral, disc, (255 * o + 128) >> 8));
    // A row's stride wider than its pixels: only w of them written
    uint16_t wide[3 * 4];
    for (int i = 0; i < 12; i++) wide[i] = 0x5A5A;
    yk_more_tile_rgb565(src, N, 1, 1, 3, 3, panel, paper, 255, 255, (uint8_t *)wide, 4 * 2);
    CHECK(wide[0] == coral && wide[3] == 0x5A5A && wide[4] == yk_more_blend565(coral, panel, 10) && wide[7] == 0x5A5A);
    // In one colour, as blit() blends a mask: the colour (dimmed by the caller) at alpha x opa over the disc
    uint8_t mask[N * N];
    for (int p = 0; p < N * N; p++) mask[p] = a[p];
    yk_more_tile_a8(mask, N, 1, 1, 3, 3, coral, panel, paper, 255, (uint8_t *)out, 3 * 2);
    CHECK(out[0] == coral && out[1] == yk_more_blend565(coral, panel, 128) && out[2] == panel && out[8] == panel);
    yk_more_tile_a8(mask, N, 1, 1, 3, 3, coral, panel, paper, o, (uint8_t *)out, 3 * 2);
    CHECK(out[2] == disc && out[0] == yk_more_blend565(coral, disc, (255 * o + 128) >> 8));
    CHECK(out[3] == yk_more_blend565(coral, disc, (10 * o + 128) >> 8));
    yk_more_tile_a8(mask, N, 1, 1, 3, 3, coral, panel, paper, 2, (uint8_t *)out, 3 * 2);  // nothing drawn at LV_OPA_MIN
    CHECK(out[0] == yk_more_blend565(panel, paper, 2) && out[4] == out[0]);
}

/** B-043's line (BOSS-2 12-05): p50, p95, p99 of the moving frames, from their count a millisecond. */
static void test_hist(void) {
    uint32_t h[YK_MORE_HIST_MS] = {0};
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 50) == -1);  // no frames
    h[16] = 100;
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 50) == 16 && yk_more_hist_pct(h, YK_MORE_HIST_MS, 99) == 16);
    // 1,000 frames: 900 at 15 ms, 90 at 25, 9 at 34, 1 at 64 and longer
    memset(h, 0, sizeof(h));
    h[15] = 900, h[25] = 90, h[34] = 9, h[YK_MORE_HIST_MS - 1] = 1;
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 50) == 15);
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 90) == 15);  // the 900th
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 95) == 25);
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 99) == 25);   // the 990th
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 100) == YK_MORE_HIST_MS - 1);
    h[25] = 89, h[34] = 10;  // one more slow one: p99 among them
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 99) == 34);
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, -1) == -1 && yk_more_hist_pct(h, YK_MORE_HIST_MS, 101) == -1);
    CHECK(yk_more_hist_pct(h, YK_MORE_HIST_MS, 0) == 15);  // the first frame's
}

int main(void) {
    test_tile();
    test_hist();
    test_pick_list();
    test_icon_scale_colour();
    test_state_line();
    test_icon_scale();
    test_pick();
    test_pick_listed();
    test_pick_kept();
    test_places();
    test_sizes();
    test_autofocus();
    test_size_classes();
    test_shown();
    test_touch_and_drag();
    test_tap();
    test_fade();
    test_words();
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "ok", checks, failures);
    return failures ? 1 : 0;
}
