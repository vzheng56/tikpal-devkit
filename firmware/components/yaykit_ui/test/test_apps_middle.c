// Host test for the app ring's middle (Yay 0.3.10): the real yk_apps.c on an LVGL that draws into a picture of the round
// screen, only what was invalidated, as LVGL does. What the middle has: the buddy (its chest-up picture, or Yay whole),
// or words, never one on the other. 审 #4122 第 3 处: beside #4120's chest-up picture yk_apps_note()'s line was drawn over
// its face, as the picture gave way to a pressed app's name only, and only the words' block was painted again.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"
#include "yk_apps.h"
#include "yk_apps_logic.h"
#include "yk_catalog.h"
#include "yk_figure.h"
#include "yk_hint.h"
#include "yk_round.h"
#include "yk_ui_priv.h"

static int failures, checks;
#define CHECK(cond)                                                \
    do {                                                           \
        checks++;                                                  \
        if (!(cond)) {                                             \
            failures++;                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

// ---------------------------------------------------------------- the screen, a point for each pixel: what drew it last

enum { NOTHING, PAPER, DISC, HEAD, YAY, WORDS, MARK };
#define SIDE (YK_CX * 2)
static uint8_t s_px[SIDE][SIDE];
static int s_painted;  // pixels painted in the last refresh

static void put(const lv_layer_t *l, int x, int y, uint8_t what) {
    const lv_area_t *c = &l->_clip_area;
    if (x >= c->x1 && x <= c->x2 && y >= c->y1 && y <= c->y2 && x >= 0 && y >= 0 && x < SIDE && y < SIDE) s_px[y][x] = what;
}
static void fill_box(const lv_layer_t *l, const lv_area_t *a, uint8_t what) {
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) put(l, x, y, what);
}

// ---------------------------------------------------------------- LVGL

struct _lv_obj_t {
    lv_event_cb_t cb[LV_EVENT_COUNT_];
};
static lv_obj_t s_screen, s_root;
static bool s_root_on;
static lv_area_t s_dirty[256];
static int s_dirty_n;
struct _lv_timer_t {
    lv_timer_cb_t cb;
    uint32_t period, last;
    bool on;
};
static lv_timer_t s_timer;
static uint32_t s_now = 1000;

uint32_t lv_tick_get(void) { return s_now; }
uint32_t lv_tick_elaps(uint32_t since) { return s_now - since; }
int64_t esp_timer_get_time(void) { return (int64_t)s_now * 1000; }
lv_obj_t *lv_obj_create(lv_obj_t *parent) {
    CHECK(parent == &s_screen && !s_root_on);
    memset(&s_root, 0, sizeof(s_root));
    s_root_on = true;
    s_dirty_n = 0;
    lv_obj_invalidate(&s_root);
    return &s_root;
}
void lv_obj_delete(lv_obj_t *o) {
    CHECK(o == &s_root && s_root_on);
    lv_event_t e = {0};
    if (o->cb[LV_EVENT_DELETE]) o->cb[LV_EVENT_DELETE](&e);
    s_root_on = false;
}
void lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ctx) {
    (void)ctx;
    o->cb[code] = cb;
}
void lv_obj_invalidate_area(lv_obj_t *o, const lv_area_t *a) {
    CHECK(o == &s_root && s_dirty_n < 256);
    if (s_dirty_n < 256) s_dirty[s_dirty_n++] = *a;
}
void lv_obj_invalidate(lv_obj_t *o) { lv_obj_invalidate_area(o, &(lv_area_t){0, 0, SIDE - 1, SIDE - 1}); }
lv_obj_t *lv_obj_get_parent(lv_obj_t *o) { return o == &s_root ? &s_screen : NULL; }
int32_t lv_obj_get_index(lv_obj_t *o) { return (void)o, 0; }
uint32_t lv_obj_get_child_count(lv_obj_t *o) { return (void)o, 1; }
void lv_obj_move_to_index(lv_obj_t *o, int32_t i) { (void)o, (void)i; }
void lv_obj_remove_style_all(lv_obj_t *o) { (void)o; }
void lv_obj_set_size(lv_obj_t *o, int32_t w, int32_t h) { (void)o, (void)w, (void)h; }
void lv_obj_set_width(lv_obj_t *o, int32_t w) { (void)o, (void)w; }
void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y) { (void)o, (void)x, (void)y; }
void lv_obj_set_scrollable(lv_obj_t *o, bool on) { (void)o, (void)on; }
void lv_obj_set_clickable(lv_obj_t *o, bool on) { (void)o, (void)on; }
void lv_obj_set_gesture_bubble(lv_obj_t *o, bool on) { (void)o, (void)on; }
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t opa, int sel) { (void)o, (void)opa, (void)sel; }
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, int sel) { (void)o, (void)c, (void)sel; }
void lv_obj_set_style_radius(lv_obj_t *o, int32_t r, int sel) { (void)o, (void)r, (void)sel; }
void lv_obj_set_style_text_font(lv_obj_t *o, const lv_font_t *f, int sel) { (void)o, (void)f, (void)sel; }
void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t c, int sel) { (void)o, (void)c, (void)sel; }
void lv_obj_set_style_text_align(lv_obj_t *o, int align, int sel) { (void)o, (void)align, (void)sel; }
lv_obj_t *lv_label_create(lv_obj_t *parent) { return (void)parent, (lv_obj_t *)NULL; }
void lv_label_set_text(lv_obj_t *o, const char *text) { (void)o, (void)text; }
void lv_label_set_long_mode(lv_obj_t *o, int mode) { (void)o, (void)mode; }
lv_obj_t *lv_layer_top(void) { return &s_screen; }

lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *ctx) {
    (void)ctx;
    s_timer = (lv_timer_t){cb, ms, s_now, true};
    return &s_timer;
}
void lv_timer_delete(lv_timer_t *t) { t->on = false; }
void lv_timer_set_period(lv_timer_t *t, uint32_t ms) { t->period = ms; }
void lv_timer_reset(lv_timer_t *t) { t->last = s_now; }
void lv_timer_set_repeat_count(lv_timer_t *t, int32_t n) { (void)t, (void)n; }
void lv_timer_set_auto_delete(lv_timer_t *t, bool on) { (void)t, (void)on; }

static struct _lv_indev_t { int unused; } s_indev;
static lv_point_t s_finger;
lv_indev_t *lv_indev_active(void) { return &s_indev; }
void lv_indev_get_point(lv_indev_t *i, lv_point_t *p) { (void)i, *p = s_finger; }
lv_dir_t lv_indev_get_gesture_dir(lv_indev_t *i) { return (void)i, LV_DIR_NONE; }
void lv_indev_wait_release(lv_indev_t *i) { (void)i; }

static const lv_font_t FONT = {YK_RINGS_NAME_PX};
const lv_font_t *cjk_font_get(int px) { return (void)px, &FONT; }
lv_layer_t *lv_event_get_layer(lv_event_t *e) { return e->layer; }
int32_t lv_font_get_line_height(const lv_font_t *f) { return f->px * 1448 / 1000; }
uint16_t lv_font_get_glyph_width(const lv_font_t *f, uint32_t c, uint32_t next) { return (void)next, (uint16_t)(c < 0x80 ? f->px / 2 : f->px); }

void lv_draw_rect_dsc_init(lv_draw_rect_dsc_t *d) { memset(d, 0, sizeof(*d)); }
void lv_draw_arc_dsc_init(lv_draw_arc_dsc_t *d) { memset(d, 0, sizeof(*d)); }
void lv_draw_line_dsc_init(lv_draw_line_dsc_t *d) { memset(d, 0, sizeof(*d)); }
void lv_draw_label_dsc_init(lv_draw_label_dsc_t *d) { memset(d, 0, sizeof(*d)); }
void lv_draw_image_dsc_init(lv_draw_image_dsc_t *d) { memset(d, 0, sizeof(*d)); }
void lv_area_increase(lv_area_t *a, int32_t w, int32_t h) { a->x1 -= w, a->x2 += w, a->y1 -= h, a->y2 += h; }
void lv_draw_arc_get_area(int32_t x, int32_t y, uint16_t r, int start, int end, int32_t w, bool rounded, lv_area_t *a) {
    (void)start, (void)end, (void)w, (void)rounded;
    *a = (lv_area_t){x - r, y - r, x + r, y + r};
}
lv_color_t lv_color_hex(uint32_t c) { return c; }
void lv_draw_rect(lv_layer_t *l, const lv_draw_rect_dsc_t *d, const lv_area_t *a) {
    if (d->bg_opa <= LV_OPA_MIN) return;
    const float cx = (a->x1 + a->x2) / 2.0f, cy = (a->y1 + a->y2) / 2.0f, r = (a->x2 - a->x1 + 1) / 2.0f;
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++)
            if (d->radius != LV_RADIUS_CIRCLE || hypotf(x - cx, y - cy) <= r) put(l, x, y, d->bg_color == YK_PANEL ? DISC : MARK);
}
void lv_draw_arc(lv_layer_t *l, const lv_draw_arc_dsc_t *d) { (void)l, (void)d; }
void lv_draw_line(lv_layer_t *l, const lv_draw_line_dsc_t *d) { (void)l, (void)d; }
void lv_draw_image(lv_layer_t *l, const lv_draw_image_dsc_t *d, const lv_area_t *a) {
    if (d->opa <= LV_OPA_MIN) return;
    const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1, cx = a->x1 + w / 2, cy = a->y1 + h / 2;
    const int hw = w * d->scale_x / 512, hh = h * d->scale_y / 512;  // about its middle, as it is scaled
    fill_box(l, &(lv_area_t){cx - hw, cy - hh, cx + hw - 1, cy + hh - 1}, HEAD);
}
static char s_said[2][64];  // the words last drawn in the middle
static int s_said_n;
void lv_draw_label(lv_layer_t *l, const lv_draw_label_dsc_t *d, const lv_area_t *a) {
    if (d->opa <= LV_OPA_MIN) return;
    const bool middle = a->x1 < YK_CX && a->x2 > YK_CX && abs((a->y1 + a->y2) / 2 - YK_CY) < 60;
    if (!middle) return;
    fill_box(l, a, WORDS);
    if (s_said_n < 2) snprintf(s_said[s_said_n++], sizeof(s_said[0]), "%s", d->text);
}

// ---------------------------------------------------------------- Yay whole, the middle's child object

struct yk_yay {
    int size, cx, cy;
    uint8_t opa;
    lv_obj_t obj;
};
static struct yk_yay s_yay;
static bool s_yay_on;
static lv_area_t yay_area(void) {
    return (lv_area_t){s_yay.cx - s_yay.size / 2, s_yay.cy - s_yay.size / 2, s_yay.cx + s_yay.size / 2 - 1, s_yay.cy + s_yay.size / 2 - 1};
}
static void yay_dirty(void) {
    const lv_area_t a = yay_area();
    lv_obj_invalidate_area(&s_root, &a);
}
yk_yay_t *yk_yay_create_kept(lv_obj_t *parent, int size, int cx, int cy, uint32_t paper) {
    (void)parent, (void)paper;
    s_yay = (struct yk_yay){.size = size, .cx = cx, .cy = cy, .opa = 255};
    s_yay_on = true;
    return &s_yay;
}
void yk_yay_delete(yk_yay_t *y) { (void)y, s_yay_on = false; }
lv_obj_t *yk_yay_obj(yk_yay_t *y) { return &y->obj; }
bool yk_yay_figure(yk_yay_t *y, const yk_figure_t *f) { return (void)y, (void)f, true; }
void yk_yay_size(yk_yay_t *y, int size) {
    if (y->size == size) return;
    yay_dirty(), y->size = size, yay_dirty();
}
void yk_yay_move(yk_yay_t *y, int cx, int cy) {
    if (y->cx == cx && y->cy == cy) return;
    yay_dirty(), y->cx = cx, y->cy = cy, yay_dirty();
}
void lv_obj_set_style_opa(lv_obj_t *o, lv_opa_t opa, int sel) {
    (void)sel;
    CHECK(o == &s_yay.obj);
    s_yay.opa = opa;
    yay_dirty();
}

esp_err_t yk_catalog_read(yk_catalog_t *out) { return (void)out, ESP_ERR_NOT_FOUND; }
esp_err_t yk_catalog_icon(const yk_catalog_entry_t *e, uint8_t *buf, size_t size) { return (void)e, (void)buf, (void)size, ESP_ERR_NOT_FOUND; }
bool yk_ui_is_english(void) { return false; }
void yk_hint_hide(void) {}
void yk_hint_note(yk_hint_event_t ev) { (void)ev; }
void yk_ui_own_taps(lv_obj_t *o) { (void)o; }
void yk_ui_tap_only(lv_obj_t *o) { (void)o; }

// ---------------------------------------------------------------- the test's hands

/** What was invalidated, painted: the paper, the ring's own drawing, then Yay over it. */
static void refresh(void) {
    lv_area_t dirty[256];
    const int n = s_dirty_n;
    memcpy(dirty, s_dirty, sizeof(dirty));
    s_dirty_n = 0, s_painted = 0;
    for (int i = 0; i < n && s_root_on; i++) {
        lv_layer_t layer = {._clip_area = dirty[i]};
        s_said_n = 0;
        fill_box(&layer, &dirty[i], PAPER);
        s_painted += (dirty[i].x2 - dirty[i].x1 + 1) * (dirty[i].y2 - dirty[i].y1 + 1);
        lv_event_t e = {.layer = &layer};
        s_root.cb[LV_EVENT_DRAW_MAIN](&e);
        const lv_area_t yay = yay_area();
        if (s_yay_on && s_yay.opa > LV_OPA_MIN) fill_box(&layer, &yay, YAY);
    }
}
static int s_both, s_empty;  // frames with a buddy and words at once; ... with neither, the ring at rest
static int has(uint8_t what) {
    int n = 0;
    for (int y = YK_CY - 80; y < YK_CY + 80; y++)
        for (int x = YK_CX - 80; x < YK_CX + 80; x++) n += s_px[y][x] == what;
    return n;
}
/** `ms` of frames, each painted and looked at (s_both, s_empty). */
static void run(int ms) {
    for (const uint32_t end = s_now + (uint32_t)ms; s_now < end && s_root_on;) {
        s_now += 8;
        if (s_timer.on && s_now - s_timer.last >= s_timer.period) s_timer.last = s_now, s_timer.cb(&s_timer);
        refresh();
        const int buddy = has(HEAD) + has(YAY), words = has(WORDS);
        s_both += buddy && words;
        s_empty += yk_apps_settled() && !buddy && !words;
    }
}
static void press(int x, int y) {
    s_finger = (lv_point_t){x, y};
    lv_event_t e = {0};
    s_root.cb[LV_EVENT_PRESSED](&e);
}
static void on_ring(const char *slug, void *ctx) { (void)slug, (void)ctx; }

static const yk_apps_item_t ITEMS[] = {{.slug = "translator", .name = "翻译", .installed = true},
                                       {.slug = "muyu", .name = "木鱼", .cached = true},
                                       {.slug = YK_APPS_MORE}};
static lv_image_dsc_t s_photo;  // the chest-up picture as yay_ui gives it: a square that fills the middle

static void open_ring(bool head) {
    s_photo.header.w = s_photo.header.h = 2 * YK_RINGS_CENTER_R;
    yk_apps_head(head ? &s_photo : NULL, false);
    s_both = s_empty = 0;
    CHECK(yk_apps_open(&s_screen, ITEMS, 3, YK_APPS_HOME, on_ring, NULL));
}

/** The ring at rest. `whole`: the middle is the buddy again, as many of its pixels as before any words, none of theirs. */
static void test_note(bool head) {
    const uint8_t buddy = head ? HEAD : YAY;
    open_ring(head);
    run(1200);
    CHECK(yk_apps_settled() && has(buddy) > 5000 && !has(WORDS));
    const int whole = has(buddy);

    // A line comes on the ring at rest: the buddy gone altogether, not only where the words are
    yk_apps_note("正在读取\n本机应用", 0);
    run(300);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS) && has(DISC));
    CHECK(s_said_n == 2 && !strcmp(s_said[0], "正在读取") && !strcmp(s_said[1], "本机应用"));
    // ... another in its place, and none: the buddy whole again
    yk_apps_note("正在获取\n应用", 0);
    run(300);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS) && !strcmp(s_said[0], "正在获取"));
    yk_apps_note(NULL, 0);
    run(300);
    CHECK(has(buddy) == whole && !has(WORDS));

    // One with a time of its own goes by itself
    yk_apps_note("连上网\n再下载", 2000);
    run(1700);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS));
    run(900);
    CHECK(has(buddy) == whole && !has(WORDS));

    // A place pressed while a line is up says its name there; let go, the line again, no buddy between them
    yk_apps_note("正在读取\n本机应用", 0);
    run(300);
    yk_apps_pose_t pose[YK_APPS_MAX + 1];
    yk_apps_layout_t lay;
    int slots[YK_APPS_MAX];
    yk_apps_item_slots(ITEMS, 3, slots);
    yk_apps_layout_at(3, slots, &lay);
    yk_apps_frame(&lay, YK_APPS_OPEN_MS, false, pose);
    press(pose[1].cx, pose[1].cy);
    run(400);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS) && !strcmp(s_said[0], "翻译"));
    s_finger = (lv_point_t){0, 0};  // off it: nothing chosen
    lv_event_t e = {0};
    s_root.cb[LV_EVENT_PRESSING](&e);
    run(400);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS) && !strcmp(s_said[0], "正在读取"));

    // Its picture changed under a line (the half came, or went): the line stays alone
    yk_apps_head(head ? NULL : &s_photo, false);
    run(300);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS));
    yk_apps_head(head ? &s_photo : NULL, false);
    run(300);
    CHECK(!has(HEAD) && !has(YAY) && has(WORDS));
    CHECK(s_both == 0 && s_empty == 0);

    // It closes: the buddy folds back into the middle, no words
    yk_apps_close(true);
    run(40);
    CHECK(s_root_on && has(buddy) && !has(WORDS));
    run(1500);
    CHECK(!s_root_on);
}

/** A line there as the ring opens: its middle never has the buddy first; and one that goes while it still opens (the card
 *  read at once): the buddy is there at the end, whichever comes to its place first, the middle or the apps. */
static void test_note_opening(bool head) {
    const uint8_t buddy = head ? HEAD : YAY;
    open_ring(head);
    yk_apps_note("正在读取\n本机应用", 0);
    for (int i = 0; i < 100 && s_root_on; i++) {
        run(8);
        CHECK(!has(HEAD) && !has(YAY));
    }
    CHECK(yk_apps_settled() && has(WORDS));
    yk_apps_close(false);
    run(40);
    for (int at = 8; at <= YK_APPS_OPEN_MS + 40; at += 8) {
        if (s_root_on) yk_apps_close(false), run(40);
        open_ring(head);
        yk_apps_note("正在读取\n本机应用", 0);
        run(at);
        yk_apps_note(NULL, 0);
        run(1200);
        const bool back = has(buddy) > 5000 && !has(WORDS);
        CHECK(back);
        if (!back) printf("  the line gone %d ms after it began to open\n", at);
    }
    yk_apps_close(false);
    run(40);
}

static bool words_alone(void) { return !has(HEAD) && !has(YAY) && has(WORDS) && has(DISC); }

/** No memory for its picture (#4123, yay_ui.c home_head): the picture let go, the middle empty for a moment, Pip there for
 *  now, then the picture, decoded. Under a line none of them shows, at whatever moment of the ring's opening they come. */
static void test_pip_first(void) {
    open_ring(true);
    run(1200);
    const int whole = has(HEAD);
    yk_apps_note("正在读取\n本机应用", 0);
    run(300);
    CHECK(words_alone());
    yk_apps_head(NULL, true);  // let go
    run(100);
    CHECK(words_alone());
    yk_apps_head(NULL, false);  // Pip for now
    run(8);
    CHECK(words_alone());
    run(300);
    CHECK(words_alone());
    yk_apps_head(&s_photo, true);  // decoded
    run(8);
    CHECK(words_alone());
    run(300);
    CHECK(words_alone());
    yk_apps_note(NULL, 0);
    run(300);
    CHECK(has(HEAD) == whole && !has(YAY) && !has(WORDS));

    // While it is Pip a line comes and goes: he gives way, and is back whole; the picture comes under the next one
    yk_apps_head(NULL, true);
    yk_apps_head(NULL, false);
    run(300);
    const int pip = has(YAY);
    CHECK(pip > 5000 && !has(HEAD) && !has(WORDS));
    yk_apps_note("连上网\n再下载", 2000);
    run(300);
    CHECK(words_alone());
    run(2300);
    CHECK(has(YAY) == pip && !has(HEAD) && !has(WORDS));
    yk_apps_note("正在获取\n应用", 0);
    run(300);
    yk_apps_head(&s_photo, true);
    run(300);
    CHECK(words_alone());
    yk_apps_note(NULL, 0);
    run(300);
    CHECK(has(HEAD) == whole && !has(YAY) && !has(WORDS));
    CHECK(s_both == 0 && s_empty == 0);
    yk_apps_close(false);
    run(40);

    // ... as the ring opens with a line: Pip and then the picture, the whole while the line alone
    for (int at = 8; at <= YK_APPS_OPEN_MS + 40; at += 8) {
        yk_apps_head(NULL, true);
        s_both = 0;
        CHECK(yk_apps_open(&s_screen, ITEMS, 3, YK_APPS_HOME, on_ring, NULL));
        yk_apps_note("正在读取\n本机应用", 0);
        run(at);
        yk_apps_head(NULL, false);
        for (int i = 0; i < 40; i++) {
            run(8);
            CHECK(!has(HEAD) && !has(YAY));
            if (i == 20) yk_apps_head(&s_photo, true);
        }
        run(1200);
        CHECK(words_alone() && s_both == 0);
        yk_apps_note(NULL, 0);
        run(300);
        CHECK(has(HEAD) == whole && !has(YAY) && !has(WORDS));
        yk_apps_close(false);
        run(40);
    }
}

int main(void) {
    test_note(true);
    test_note(false);
    test_note_opening(true);
    test_note_opening(false);
    test_pip_first();
    printf("yk_apps middle: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
