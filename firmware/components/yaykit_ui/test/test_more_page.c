// Host test for 「我的应用」 itself (Yay 0.3.10): the real yk_more.c on an LVGL whose draw buffers are real (stub_more/), its
// drawing on a picture of the round screen, its memory counted here. A device restarted by itself (三号机, 12-24 03:30:00,
// StoreProhibited at 0): its page opened in colour with 1.39 MB of PSRAM free, made one icon in colour, had no room for
// the next, went to one colour, and wrote the first icon there through icon_px, never asked for, as icon_tmp was there.
//
// Here: that page with that much PSRAM; every allocation of a walk through the page failing in turn (one alone, three in
// a row, all from there on until the page closes): in colour, in colour then short of PSRAM (in one colour from then on),
// in one colour, in colour again, dragged and tapped in each, closed and opened again. Built with ASan: a write through
// a NULL or past a buffer ends it. What is on the glass is looked at too: never a picture on a page in one colour, never
// a mask on one in colour for an app that has one, one failed allocation costs one app its icon at most, and closed, nothing is held.
#include <stdio.h>
#define puts(line) (void)(line)  // (the taps' lines, thousands of them here)
#include "../yk_more.c"
#undef puts

static int failures, checks;
#define CHECK(cond)                                                \
    do {                                                           \
        checks++;                                                  \
        if (!(cond)) {                                             \
            failures++;                                            \
            if (failures < 40) printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, s_what); \
        }                                                          \
    } while (0)
static char s_what[96] = "";

// ---------------------------------------------------------------- PSRAM: counted, short of, failing at the one wanted

#define LIVE_MAX 4096
#define AMPLE ((size_t)7 << 20)
#define BLOCK 8  // what the device's allocator takes beside a block, about
static struct { void *p; size_t n; } s_live[LIVE_MAX];
static int s_live_n;
static size_t s_held, s_psram = AMPLE;           // held now, and all there is
static int s_nth, s_fail_from, s_fail_n;         // allocations asked for so far; those from the fail_from'th on fail, fail_n
static bool s_storm;                             // ... or all of them from there on until the page closes
static int s_failed;                             // how many did

static void *take(size_t n) {
    s_nth++;
    const bool fail = s_fail_from && s_nth >= s_fail_from && (s_storm || s_nth < s_fail_from + s_fail_n);
    if (fail || s_held + n + BLOCK > s_psram || s_live_n == LIVE_MAX) return s_failed += fail, (void *)NULL;
    void *p = malloc(n);
    memset(p, 0xA5, n);  // as the heap leaves it
    s_live[s_live_n].p = p, s_live[s_live_n++].n = n;
    s_held += n + BLOCK;
    return p;
}
static void give(void *p) {
    if (!p) return;
    for (int i = s_live_n - 1; i >= 0; i--)
        if (s_live[i].p == p) {
            s_held -= s_live[i].n + BLOCK;
            s_live[i] = s_live[--s_live_n];
            free(p);
            return;
        }
    CHECK(!"freed twice, or never had");
}
void *heap_caps_malloc(size_t n, int caps) { return (void)caps, take(n); }
void *heap_caps_calloc(size_t n, size_t size, int caps) {
    (void)caps;
    void *p = take(n * size);
    return p ? memset(p, 0, n * size) : NULL;
}
void heap_caps_free(void *p) { give(p); }
size_t heap_caps_get_free_size(int caps) { return (void)caps, s_psram > s_held ? s_psram - s_held : 0; }

// ---------------------------------------------------------------- LVGL

#define SIDE 466
static uint16_t s_glass[SIDE * SIDE];  // what is on the glass, as LVGL draws the page
static uint32_t s_now = 1000;
static int64_t s_us;
uint32_t lv_tick_get(void) { return s_now; }
uint32_t lv_tick_elaps(uint32_t since) { return s_now - since; }
int64_t esp_timer_get_time(void) { return (int64_t)s_now * 1000 + (s_us += 60); }  // so that prep_step() has an end

lv_draw_buf_t *lv_draw_buf_create(uint32_t w, uint32_t h, uint32_t cf, uint32_t stride) {
    lv_draw_buf_t *b = take(sizeof(*b));
    if (!b) return NULL;
    if (!stride) stride = cf == LV_COLOR_FORMAT_A8 ? w : 2 * w;
    const uint32_t size = stride * h + (cf == LV_COLOR_FORMAT_RGB565A8 ? stride / 2 * h : 0);
    uint8_t *data = take(size);
    if (!data) return give(b), (lv_draw_buf_t *)NULL;
    *b = (lv_draw_buf_t){.header = {cf, w, h, stride}, .data_size = size, .data = data};
    return b;
}
void lv_draw_buf_destroy(lv_draw_buf_t *b) { give(b->data), give(b); }
void lv_draw_buf_clear(lv_draw_buf_t *b, const lv_area_t *a) { (void)a, memset(b->data, 0, b->data_size); }
int lv_draw_buf_init(lv_draw_buf_t *b, uint32_t w, uint32_t h, uint32_t cf, uint32_t stride, void *data, uint32_t size) {
    CHECK(stride * h <= size);
    *b = (lv_draw_buf_t){.header = {cf, w, h, stride}, .data_size = size, .data = data};
    return 1;
}
void lv_draw_image_dsc_init(lv_draw_image_dsc_t *d) { *d = (lv_draw_image_dsc_t){.opa = LV_OPA_COVER}; }
void lv_draw_image(lv_layer_t *layer, const lv_draw_image_dsc_t *d, const lv_area_t *a) { (void)layer, (void)d, (void)a; }
static int s_rects;
void lv_draw_rect_dsc_init(lv_draw_rect_dsc_t *d) { *d = (lv_draw_rect_dsc_t){0}; }
void lv_draw_rect(lv_layer_t *layer, const lv_draw_rect_dsc_t *d, const lv_area_t *a) {
    CHECK(layer->draw_buf->header.cf != LV_COLOR_FORMAT_RGB565 && d->radius == LV_RADIUS_CIRCLE && a->x2 >= a->x1);
    s_rects++;
}

struct _lv_obj_t { lv_event_cb_t cb[LV_EVENT_COUNT_]; bool on; };
static lv_obj_t s_screen, s_root_obj, s_canvas_obj, s_top, s_sys;
static lv_draw_buf_t *s_canvas_buf;
lv_event_code_t lv_event_get_code(lv_event_t *e) { return e->code; }
lv_layer_t *lv_event_get_layer(lv_event_t *e) { return e->layer; }
static void send(lv_event_cb_t cb, lv_event_code_t code, lv_layer_t *layer) {
    lv_event_t e = {code, layer};
    if (cb) cb(&e);
}
lv_obj_t *lv_obj_create(lv_obj_t *parent) {
    CHECK(parent == &s_screen && !s_root_obj.on);
    s_root_obj = (lv_obj_t){.on = true};
    return &s_root_obj;
}
lv_obj_t *lv_canvas_create(lv_obj_t *parent) {
    CHECK(parent == &s_root_obj);
    s_canvas_obj = (lv_obj_t){.on = true};
    return &s_canvas_obj;
}
void lv_obj_delete(lv_obj_t *o) {
    CHECK(o->on);
    send(o->cb[LV_EVENT_DELETE], LV_EVENT_DELETE, NULL);
    o->on = false;
}
void lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ctx) { (void)ctx, o->cb[code] = cb; }
void lv_obj_invalidate_area(lv_obj_t *o, const lv_area_t *a) { (void)a; CHECK(o == &s_root_obj && o->on); }
void lv_obj_invalidate(lv_obj_t *o) { (void)o; }
lv_obj_t *lv_obj_get_parent(lv_obj_t *o) { return o == &s_root_obj ? &s_screen : NULL; }
int32_t lv_obj_get_index(lv_obj_t *o) { return (void)o, 0; }
uint32_t lv_obj_get_child_count(lv_obj_t *o) { return o == &s_screen; }
lv_obj_t *lv_obj_get_child(lv_obj_t *o, int32_t i) { return (void)o, (void)i, &s_root_obj; }
bool lv_obj_is_hidden(lv_obj_t *o) { return (void)o, false; }
lv_obj_t *lv_layer_top(void) { return &s_top; }
lv_obj_t *lv_layer_sys(void) { return &s_sys; }

void lv_canvas_set_draw_buf(lv_obj_t *o, lv_draw_buf_t *b) {
    CHECK(o == &s_canvas_obj);
    s_canvas_buf = b;
}
void lv_canvas_init_layer(lv_obj_t *o, lv_layer_t *layer) {
    CHECK(o == &s_canvas_obj);
    const lv_area_t all = {0, 0, (int)s_canvas_buf->header.w - 1, (int)s_canvas_buf->header.h - 1};
    *layer = (lv_layer_t){s_canvas_buf, (int)s_canvas_buf->header.cf, all, all};
}
void lv_canvas_finish_layer(lv_obj_t *o, lv_layer_t *layer) { (void)o, (void)layer; }

struct _lv_display_t { int unused; };
static lv_display_t s_display;
static lv_event_cb_t s_disp_cb[LV_EVENT_COUNT_];
lv_display_t *lv_display_get_default(void) { return &s_display; }
void lv_display_add_event_cb(lv_display_t *d, lv_event_cb_t cb, lv_event_code_t code, void *ctx) {
    (void)d, (void)ctx;
    CHECK(!s_disp_cb[code]);  // the page before's taken away
    s_disp_cb[code] = cb;
}
uint32_t lv_display_remove_event_cb_with_user_data(lv_display_t *d, lv_event_cb_t cb, void *ctx) {
    (void)d, (void)ctx;
    uint32_t n = 0;
    for (int c = 0; c < LV_EVENT_COUNT_; c++)
        if (s_disp_cb[c] == cb) s_disp_cb[c] = NULL, n++;
    return n;
}

struct _lv_timer_t { lv_timer_cb_t cb; bool on, paused; };
static lv_timer_t s_timer;
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *ctx) {
    (void)ms, (void)ctx;
    CHECK(!s_timer.on);
    s_timer = (lv_timer_t){cb, true, false};
    return &s_timer;
}
void lv_timer_delete(lv_timer_t *t) { t->on = false; }
void lv_timer_pause(lv_timer_t *t) { t->paused = true; }
void lv_timer_resume(lv_timer_t *t) { t->paused = false; }

struct _lv_indev_t { lv_point_t at; };
static lv_indev_t s_finger;
lv_indev_t *lv_indev_active(void) { return &s_finger; }
void lv_indev_get_point(lv_indev_t *i, lv_point_t *p) { *p = i->at; }
static const lv_font_t FONTS[] = {{36}, {32}, {28}, {24}, {22}, {20}, {18}, {16}};
const lv_font_t *cjk_font_get(int px) {
    for (size_t i = 0; i < sizeof(FONTS) / sizeof(FONTS[0]); i++)
        if (FONTS[i].px == px) return &FONTS[i];
    return NULL;
}
int32_t lv_font_get_line_height(const lv_font_t *f) { return f->px * 5 / 4; }
uint16_t lv_font_get_glyph_width(const lv_font_t *f, uint32_t c, uint32_t next) { return (void)next, (uint16_t)(c < 128 ? f->px / 2 : f->px); }

// ---------------------------------------------------------------- the rest of yaykit_ui and the board

bool yk_ui_is_english(void) { return false; }
static size_t s_poses;  // the buddies' poses no screen shows, in PSRAM beside the page
static int s_spared;
size_t yk_yay_spare(void) {
    const size_t had = s_poses;
    s_held -= had, s_poses = 0, s_spared += had > 0;
    return had;
}
void yk_ui_own_taps(lv_obj_t *root) { (void)root; }
void yk_draw_in_use(lv_layer_t *layer, int cx, int cy, float r, float k, lv_opa_t opa) {
    (void)layer, (void)cx, (void)cy, (void)r, (void)k, (void)opa;
}
/** Words: a solid block in the middle of their area, as wide as they are and as tall as the font. */
void yk_draw_text(lv_layer_t *layer, const char *str, const lv_font_t *font, uint32_t color, lv_opa_t opa, const lv_area_t *a) {
    if (!str[0] || opa <= LV_OPA_MIN) return;
    int w = 0;
    for (const char *c = str; *c; c++) w += (*c & 0xC0) != 0x80 ? (*c & 0x80 ? font->px : font->px / 2) : 0;
    const int cx = (a->x1 + a->x2) / 2, cy = (a->y1 + a->y2) / 2;
    const lv_area_t b = {cx - w / 2, cy - font->px / 2, cx + (w - 1) / 2, cy + (font->px - 1) / 2};
    lv_area_t in;
    if (!overlap(&in, &b, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    lv_draw_buf_t *d = layer->draw_buf;
    for (int y = in.y1; y <= in.y2; y++)
        for (int x = in.x1; x <= in.x2; x++) {
            uint8_t *row = d->data + (y - layer->buf_area.y1) * d->header.stride;
            if (d->header.cf == LV_COLOR_FORMAT_A8) row[x - layer->buf_area.x1] = 255;
            else ((uint16_t *)row)[x - layer->buf_area.x1] = lv_color_to_u16(color);
        }
}

static bool s_direct, s_direct_ok = true;
static _Alignas(16) uint8_t s_half[2][SIDE * 24 * 2];
static int s_sent;
esp_err_t board_direct_begin(void) { return s_direct_ok ? (s_direct = true, ESP_OK) : ESP_FAIL; }
esp_err_t board_direct_end(void) { return s_direct = false, ESP_OK; }
esp_err_t board_direct_halves(uint8_t *half[2], size_t *bytes) {
    half[0] = s_half[0], half[1] = s_half[1], *bytes = sizeof(s_half[0]);
    return s_direct ? ESP_OK : ESP_FAIL;
}
esp_err_t board_direct_send(int k, int x, int y, int w, int h, bool wait) {
    (void)k, (void)wait;  // (what it sent is not kept: look() has LVGL draw the page again)
    CHECK(s_direct && !(x & 1) && !(y & 1) && !(w & 1) && x >= 0 && y >= 0 && x + w <= SIDE && y + h <= SIDE);
    s_sent++;
    return ESP_OK;
}

/** The page drawn by LVGL into `px`, all of the screen. */
static void render(uint16_t *px) {
    const lv_area_t all = {0, 0, SIDE - 1, SIDE - 1};
    lv_draw_buf_t b = {.header = {LV_COLOR_FORMAT_RGB565, SIDE, SIDE, 2 * SIDE}, .data_size = 2 * SIDE * SIDE, .data = (uint8_t *)px};
    lv_layer_t layer = {&b, LV_COLOR_FORMAT_RGB565, all, all};
    for (int i = 0; i < SIDE * SIDE; i++) px[i] = lv_color_to_u16(YK_PAPER);
    if (!s_root_obj.on) return;
    send(s_root_obj.cb[LV_EVENT_DRAW_MAIN_BEGIN], LV_EVENT_DRAW_MAIN_BEGIN, &layer);
    send(s_root_obj.cb[LV_EVENT_DRAW_MAIN], LV_EVENT_DRAW_MAIN, &layer);
    send(s_root_obj.cb[LV_EVENT_DRAW_POST_END], LV_EVENT_DRAW_POST_END, &layer);
}
static void refresh(void) {
    if (s_direct) return;
    static const lv_event_code_t BEFORE[] = {LV_EVENT_REFR_START, LV_EVENT_RENDER_START, LV_EVENT_FLUSH_WAIT_START, LV_EVENT_FLUSH_WAIT_FINISH};
    static const lv_event_code_t AFTER[] = {LV_EVENT_FLUSH_START, LV_EVENT_FLUSH_FINISH, LV_EVENT_RENDER_READY, LV_EVENT_REFR_READY};
    for (int i = 0; i < 4; i++) send(s_disp_cb[BEFORE[i]], BEFORE[i], NULL);
    render(s_glass);
    for (int i = 0; i < 4; i++) send(s_disp_cb[AFTER[i]], AFTER[i], NULL);
}
lv_draw_buf_t *lv_snapshot_take(lv_obj_t *o, uint32_t cf) {
    CHECK(o == &s_root_obj && cf == LV_COLOR_FORMAT_RGB565);
    lv_draw_buf_t *b = lv_draw_buf_create(SIDE, SIDE, cf, 0);
    if (b) render((uint16_t *)b->data);
    return b;
}
static void tick_on(void) {
    s_now += 4 * FRAME_MS;  // (a busy LVGL: fewer frames to draw here)
    if (s_timer.on && !s_timer.paused) s_timer.cb(&s_timer);
}
/** Until nothing is left to do (the timer pauses itself), 2 s at most: said to be so. */
static void settle(void) {
    for (int i = 0; i < 1200 && s_timer.on && !s_timer.paused; i++) tick_on();
    CHECK(!s_timer.on || s_timer.paused);
}

// ---------------------------------------------------------------- the apps

// A picture in colour is magenta, a mask cyan, a first character the ink's white: told apart however dimmed.
static uint8_t s_col[YK_MORE_ICON_RGB565A8_BYTES], s_a8[64 * 64];
static char s_name[YK_MORE_MAX][24];
static yk_more_item_t s_item[YK_MORE_MAX];
#define NO_ICON 4       // this one has none at all
#define ONLY_BUILTIN 1  // this one only one for a page in one colour (icon_builtin: 作业伙伴, taken off the store)
#define ONLY_A8 5       // with s_only_a8: this one the store's own, in one colour, on a page in colour too
static bool s_only_a8;

/** Round ones; `square`: opaque all over, as some apps' are (聚会玩's), half as big again in PSRAM. */
static void art(bool square) {
    for (int p = 0; p < 64 * 64; p++) {
        const int dx = p % 64 - 32, dy = p / 64 - 32;
        s_col[2 * p] = 0x1F, s_col[2 * p + 1] = 0xF8;
        s_a8[p] = s_col[2 * 64 * 64 + p] = square || dx * dx + dy * dy < 28 * 28 ? 255 : 0;
    }
}
static void items(int n, bool colour) {
    for (int i = 0; i < n; i++) {
        snprintf(s_name[i], sizeof(s_name[i]), "应用%d", i);
        s_item[i] = (yk_more_item_t){.slug = s_name[i], .name = s_name[i], .icon = s_a8, .icon_color = 0x00FFFF,
                                     .where = i < 2 ? YK_MORE_SLOT : i < 5 ? YK_MORE_CACHE : YK_MORE_CLOUD,
                                     .current = i == 0, .update = i == 1, .recommended = i == 6, .size = 3000000};
        if (colour) s_item[i].icon_rgb565a8 = s_col;
        if (i == NO_ICON) s_item[i].icon = s_item[i].icon_rgb565a8 = NULL;
        if (i == ONLY_BUILTIN) s_item[i].icon_rgb565a8 = NULL, s_item[i].icon_builtin = colour;
        if (i == ONLY_A8 && s_only_a8) s_item[i].icon_rgb565a8 = NULL;
    }
}

enum { NOTHING, PICTURE, MASK, WORD };
/** What is on app i's disc on the glass: by the middle of it. */
static int seen_in(const uint16_t *glass, int i) {
    const uint16_t c = glass[s.app[i].cy * SIDE + s.app[i].cx];
    const int r = (c >> 11) * 255 / 31, g = (c >> 5 & 63) * 255 / 63;
    return r - g > 25 ? PICTURE : g - r > 25 ? MASK : g > 80 ? WORD : NOTHING;
}
static int seen(int i) { return seen_in(s_glass, i); }
/** Drawn again, all of it, and looked at. How many apps that should have an icon there have not. */
static int look(void) {
    if (!s.root) return 0;
    refresh();
    int lost = 0, n = 0;
    for (int i = 0; i < s.n; i++) {
        if (!s.app[i].shown) continue;
        const int what = seen(i);
        n++;
        const int want = s.colour && s_item[i].icon_rgb565a8                       ? PICTURE
                         : s_item[i].icon && !(s.colour && s_item[i].icon_builtin) ? MASK
                                                                                   : WORD;
        const bool icon = want != WORD;
        CHECK(what != (want == PICTURE ? MASK : PICTURE));  // never one with a colour one in one colour, nor the other way
        CHECK(want != WORD || what != MASK);
        if (icon && what != want) lost++;
        if (!s.colour) CHECK(what != NOTHING);  // no memory for its icon: its first character, never an empty disc
        if (!icon && !s_failed) CHECK(what == WORD);
    }
    CHECK(n >= 3);  // (the last app in the middle: few round it)
    CHECK(s.colour == !!s_stats.colour);
    CHECK(!s.colour || (s.icon_bytes <= YK_MORE_ICONS_BUDGET));
    size_t held = 0;
    for (int i = 0; i < s.n; i++)
        for (int g = 0; g < GLYPHS; g++) held += s.app[i].ico[g].buf ? s.app[i].ico[g].buf->data_size : 0;
    CHECK(held == s.icon_bytes);
    return lost;
}

/** Nothing left to make: every app with an icon has the one it is drawn with now; with memory for all (`rest`)
 *  the sizes at rest too, so that one dragged past is not drawn from its 64 x 64. */
static void all_made(bool rest) {
    for (int i = 0; s.root && i < s.n; i++) {
        const app_t *a = &s.app[i];
        const bool icon = s.colour ? a->color != NULL : a->icon != NULL;
        if (icon) CHECK(a->ico[size_now(i)].buf);
        for (int g = 0; rest && icon && g < GLYPHS; g++)
            if (yk_more_class_at_rest(g)) CHECK(a->ico[g].buf);
    }
}

static int s_told;
static void told(int index, void *ctx) { (void)index, (void)ctx, s_told++; }
static void finger(lv_event_code_t code, int x, int y) {
    s_finger.at = (lv_point_t){x, y};
    send(s_root_obj.cb[code], code, NULL);
}
static void drag(int dx, int dy) {
    finger(LV_EVENT_PRESSED, YK_CX, YK_CY);
    for (int k = 1; k <= 2; k++) {
        tick_on();
        finger(LV_EVENT_PRESSING, YK_CX + dx * k / 2, YK_CY + dy * k / 2);
        refresh();
    }
    finger(LV_EVENT_RELEASED, YK_CX + dx, YK_CY + dy);
    finger(LV_EVENT_CLICKED, YK_CX + dx, YK_CY + dy);
}
/** Everything a finger does there: dragged out, tapped (one to download comes to the middle), dragged back. */
static int play(void) {
    drag(-150, 70);
    settle();
    const int lost = look();
    yk_more_tap(s.n - 1);
    settle();
    drag(160, -90);
    settle();
    return LV_MAX(lost, look());
}
static void shut(void) {
    yk_more_close();
    CHECK(!yk_more_is_open() && !s_root_obj.on && !s_timer.on && !s_direct);
    CHECK(s_live_n == 0 && s_held == 0);  // all given back
    s_psram = AMPLE;
    s_storm = false;  // it lasts until the page closes ...
    if (s_fail_from && s_nth >= s_fail_from) s_fail_from = 0;  // ... and comes once
}

#define APPS 9
/** The page in colour (`colour`), short of PSRAM after its first frame (`runs_short`). The most apps without an icon. */
static int page(bool colour, bool runs_short) {
    items(APPS, colour);
    if (!yk_more_open(&s_screen, s_item, APPS, told, NULL)) {
        CHECK(s_failed);  // only for no memory, and then nothing is left of it
        shut();
        return 0;
    }
    refresh();
    if (!s_failed) CHECK(s.colour == colour);
    if (runs_short) s_psram = s_held + YK_MORE_PSRAM_FLOOR + 8 * 1024;  // no room for one more in colour
    settle();
    if (runs_short) CHECK(!s.colour);
    int lost = look();
    if (runs_short) s_psram = AMPLE;  // what it had to give back others got, and gave back: its icons in one colour whole
    if (runs_short) s.prep = true, lv_timer_resume(s.timer), settle();
    all_made(!s_failed && !runs_short);
    lost = LV_MAX(lost, play());
    int most, box[4];
    if (!colour) CHECK(yk_more_dev_direct_check(&most, box) >= (s_failed ? -1 : 0));  // (its two buffers fail too)
    shut();
    return lost;
}

// The pages gone through, one after the other: in colour; in colour that runs short (in one colour from then on); in one
// colour; in colour again.
enum { COLOUR, SHORT, MONO, KINDS };
static int kind(int k) { return page(k % KINDS != MONO, k % KINDS == SHORT); }

/** A page of kind `k` for each of its allocations, which fails (and those after it: `run` in a row, or with `storm` all
 *  of them until it closes); the next kind of page after them as if nothing had been. How many there are. */
static int every_failure(int k, int run, bool storm) {
    s_nth = s_failed = 0;
    CHECK(kind(k) == 0);
    const int all = s_nth;
    CHECK(all > 100);
    int cost = 0;
    for (int n = 1; n <= all; n += storm ? 1 : run) {
        snprintf(s_what, sizeof(s_what), "page %d: allocation %d of %d failed, %d in a row", k, n, all, storm ? all : run);
        s_nth = s_failed = 0;
        s_fail_from = n, s_fail_n = run, s_storm = storm;
        const int lost = kind(k);
        CHECK(s_failed > 0 && !s_fail_from);
        CHECK(storm || lost <= run);  // one failed: one app's icon at most
        cost += lost > 0;
    }
    CHECK(run == 1 && k == COLOUR ? cost == 0 : cost > 0);  // some were an icon's; in colour one alone costs none its
    snprintf(s_what, sizeof(s_what), "page %d after the failures", k + 1);
    s_failed = 0;
    CHECK(kind(k + 1) == 0);
    s_what[0] = 0;
    return all;
}

/** One app without its colour one keeps none of the others from theirs (0.3.10, 用户 12-24): the one with one for a page in one
 *  colour alone has its first character, the store's own in one colour that; short of PSRAM, all of them in one colour. */
static void one_without(void) {
    snprintf(s_what, sizeof(s_what), "one without");
    s_only_a8 = true;
    CHECK(page(true, false) == 0 && page(true, true) == 0 && page(false, false) == 0);
    for (int only = 0; only < APPS; only++) {  // ... and one alone in colour
        items(APPS, true);
        for (int i = 0; i < APPS; i++)
            if (i != only) s_item[i].icon_rgb565a8 = NULL, s_item[i].icon_builtin = true;
        s_item[only].icon = s_a8, s_item[only].icon_rgb565a8 = s_col, s_item[only].icon_builtin = false;
        CHECK(yk_more_open(&s_screen, s_item, APPS, told, NULL));
        refresh(), settle();
        CHECK(s.colour && look() == 0 && play() == 0 && s.colour);
        shut();
    }
    s_only_a8 = false;
    s_what[0] = 0;
}

/** The device's page: 20 apps, 19 with a picture and a mask, `psram` free as it opens. True: in colour to the end. */
static bool device(size_t psram) {
    items(20, true);
    s_item[ONLY_BUILTIN] = (yk_more_item_t){.slug = "1", .name = "1", .icon = s_a8, .icon_color = 0x00FFFF, .icon_rgb565a8 = s_col};
    s_psram = psram;
    CHECK(yk_more_open(&s_screen, s_item, 20, told, NULL));
    refresh();
    settle();
    const bool colour = s.colour;
    CHECK(look() == 0);
    drag(-150, 70);
    settle();
    CHECK(look() == 0);
    shut();
    return colour;
}

/** The page of 20 apps, in colour or not, dragged so that each of them comes to the middle, one after the other, `rounds`
 *  times, and the least PSRAM free while it was open; `every`: none without its icon at rest. In colour to the end? */
static bool dragged(bool colour_in, size_t psram, int rounds, bool every, size_t *least) {
    items(20, colour_in);
    s_psram = psram;
    CHECK(yk_more_open(&s_screen, s_item, 20, told, NULL));
    refresh(), settle();
    size_t low = heap_caps_get_free_size(0);
    for (int i = 1; i <= 20 * rounds; i++) {
        yk_more_tap(i % 20);  // (one not shown: nothing)
        move_to(i % 20);
        for (int k = 0; k < 400 && s_timer.on && !s_timer.paused; k++) {
            tick_on();
            low = LV_MIN(low, heap_caps_get_free_size(0));
            if (k % 8) continue;
            static uint16_t now[SIDE * SIDE];
            render(now);  // on its way too: never a first character in the place of an icon it has
            for (int j = 0; j < s.n; j++)  // ... nor an empty disc
                if (s.app[j].shown && (s.colour ? s.app[j].color : s.app[j].icon))
                    CHECK(seen_in(now, j) == (s.colour ? PICTURE : MASK));
        }
        settle();
        const int lost = look();
        CHECK(lost == 0 || !every);
        all_made(false);
        low = LV_MIN(low, heap_caps_get_free_size(0));
    }
    const bool colour = s.colour;
    if (least) *least = low;
    shut();
    return colour;
}
static bool device_round(size_t psram, size_t *least) { return dragged(true, psram, 1, true, least); }

/** The page at its hardest (审 #4155, 12-24): `n` apps, every one with a square picture in colour (opaque all over), names
 *  as long as they come (`longer`) or as they are, each to the middle twice, then 40 drags anywhere. In colour to the end? */
static bool hardest(int n, bool longer, size_t psram, size_t *least) {
    static char name[YK_MORE_MAX][48];
    art(true);
    for (int i = 0; i < n; i++) {
        snprintf(name[i], sizeof(name[i]), longer ? "应用%d名字很长很长很长一行写不下" : "聚会玩%d", i);
        s_item[i] = (yk_more_item_t){.slug = name[i], .name = name[i], .icon = s_a8, .icon_color = 0x00FFFF,
                                     .icon_rgb565a8 = s_col, .current = i == 0, .update = i == 1, .recommended = i % 3 == 0,
                                     .where = i < 2 ? YK_MORE_SLOT : i < 5 ? YK_MORE_CACHE : YK_MORE_CLOUD, .size = 3000000,
                                     .eta_s = 20 + i};
    }
    s_psram = psram;
    CHECK(yk_more_open(&s_screen, s_item, n, told, NULL));
    refresh(), settle();
    size_t low = heap_caps_get_free_size(0);
    unsigned seed = 1224;
    for (int k = 0; k < 2 * n + 40 && s.colour; k++) {
        if (k < 2 * n) {
            move_to((k + 1) % n);
        } else {
            seed = seed * 1103515245u + 12345u;
            drag((int)(seed >> 16 & 511) - 256, (int)(seed >> 8 & 511) - 256);
        }
        for (int t = 0; t < 400 && s_timer.on && !s_timer.paused; t++) {
            tick_on();
            if (!(t % 8)) refresh();
            low = LV_MIN(low, heap_caps_get_free_size(0));
        }
        settle();
        CHECK(look() == 0);
        low = LV_MIN(low, heap_caps_get_free_size(0));
    }
    const bool colour = s.colour;
    if (least) *least = low;
    shut();
    art(false);
    return colour;
}

/** A photo on the clock face and one word said since the start (its 192 KB stay): 858 KB free as the page opens, and the
 *  device takes up to 35 KB more of it than the page here. In colour however long it is dragged about, at its hardest and
 *  with as many apps as there are (the list's 30, two more in the slots), 14 KB to spare then, 57 with 20 (统管, 12-24:
 *  round icons went to one colour as it was dragged, square ones as it opened; 审 #4155: 11.6 KB short with 20 square). */
static void photo_and_a_word(void) {
    yk_more_psram_floor(512u * 1024u);
    static const int N[] = {20, 21, 30, 32};
    size_t least;
    for (int k = 0; k < 8; k++) {
        snprintf(s_what, sizeof(s_what), "a photo and a word, %d apps, %s names", N[k / 2], k % 2 ? "long" : "short");
        const size_t spare = N[k / 2] <= 21 ? 48 * 1024 : 12 * 1024;
        CHECK(hardest(N[k / 2], k % 2, 858000 - 35 * 1024 - spare, &least) && least >= 512u * 1024u - 48u * 1024u);
    }
    snprintf(s_what, sizeof(s_what), "a photo and a word, round icons");
    CHECK(dragged(true, 858000 - 35 * 1024, 2, true, &least) && least >= 512u * 1024u - 48u * 1024u);
    yk_more_psram_floor(0);
    s_what[0] = 0;
}

/** The marks' masks now (arrows, the in-use rings). */
static int marks(void) {
    int n = 0;
    for (int h = 0; h < DISC_N; h++) n += (s.arrow[h] != NULL) + (s_dir.ring[h] != NULL);
    return n;
}
/** ... one each size passed: they go before the page's colour does, once nothing else will do and not before, and drawn
 *  again they are as they were. */
static void marks_go_first(void) {
    snprintf(s_what, sizeof(s_what), "the marks go first");
    static uint16_t was[SIDE * SIDE];
    yk_more_psram_floor(512u * 1024u);
    items(20, true);
    CHECK(yk_more_open(&s_screen, s_item, 20, told, NULL));
    settle();
    for (int k = 1; k <= 40; k++) drag(k % 2 ? -90 : 80, k % 3 ? 60 : -70), settle();
    render(was);
    s_psram = s_held + 512u * 1024u;
    CHECK(marks() > 4 && !room_now(4096));
    s_psram += 200 * 1024;  // this page's own other sizes make the room: the marks stay
    const int had = marks();
    CHECK(icon_room(4096) && marks() == had);
    for (int k = 0; k < 500 && marks(); k++) s_psram = s_held + 512u * 1024u + 4095, icon_room(4096);  // nothing else left
    CHECK(marks() == 0 && s.colour && !marks_free());
    s_psram = AMPLE;
    render(s_glass);
    CHECK(marks() > 0 && !memcmp(was, s_glass, sizeof(was)));  // the arrows made again
    s_psram = s_held + 512u * 1024u + 4096;  // room as it is, all that is left to go the marks: they stay
    const int again = marks();
    CHECK(icon_room(4096) && marks() == again);
    shut();
    yk_more_psram_floor(0);
    s_what[0] = 0;
}

/** Pictures given back for one drawn now, the farthest from the middle first, are made again once there is memory. */
static void given_back(void) {
    for (int colour = 0; colour < 2; colour++) {
        snprintf(s_what, sizeof(s_what), "given back, %s", colour ? "in colour" : "in one colour");
        items(APPS, colour);
        CHECK(yk_more_open(&s_screen, s_item, APPS, told, NULL));
        refresh(), settle(), all_made(true);
        const size_t had = s.icon_bytes;
        s_psram = s_held + YK_MORE_PSRAM_FLOOR - 40 * 1024;
        CHECK(icon_room(4096) && s.icon_bytes < had && look() == 0);  // none of those drawn
        s_psram = AMPLE;
        s.prep = true, lv_timer_resume(s.timer), settle();
        all_made(true);
        CHECK(s.icon_bytes == had);
        shut();
    }
    s_what[0] = 0;
}

/** In one colour with less and less: what it leaves free (YK_MORE_PSRAM_FLOOR_MONO) it does leave, its letters, marks and
 *  scratch aside, and an icon there was no room for at a size is still there, from its 64 x 64, until it is made. */
static void mono_short(void) {
    for (int square = 0; square < 2; square++) {
        art(square);
        for (size_t psram = 700000; psram >= 420000; psram -= 40000) {  // (at 420,000 first characters for some)
            snprintf(s_what, sizeof(s_what), "one colour, %u free", (unsigned)psram);
            size_t least;
            CHECK(!dragged(false, psram, 1, psram >= 460000, &least));
            CHECK(least >= YK_MORE_PSRAM_FLOOR_MONO - 4096u);
        }
    }
    art(false);
    // To the byte, whatever the caller has it leave in colour (less than that: that)
    static const size_t FLOOR[] = {0, 512u * 1024u, 100u * 1024u};
    for (int f = 0; f < 3; f++) {
        snprintf(s_what, sizeof(s_what), "one colour, floor %u", (unsigned)FLOOR[f]);
        yk_more_psram_floor(FLOOR[f]);
        items(APPS, false);
        CHECK(yk_more_open(&s_screen, s_item, APPS, told, NULL));
        refresh(), settle();
        while (s_psram = s_held, icon_room(4096)) {}  // all that may be given back is
        const size_t leaves = LV_MIN(FLOOR[f] ? FLOOR[f] : YK_MORE_PSRAM_FLOOR, YK_MORE_PSRAM_FLOOR_MONO);
        s_psram = s_held + leaves + 4095;
        CHECK(!icon_room(4096));
        s_psram++;
        CHECK(icon_room(4096));
        shut();
    }
    yk_more_psram_floor(0);
    s_what[0] = 0;
}

/** In colour with room for the sizes drawn now and none of the others, then short of PSRAM as it is dragged: in one colour, and
 *  once there is memory all of its sizes made, those there was no room for in colour too. */
static void late_mono(void) {
    snprintf(s_what, sizeof(s_what), "in one colour late");
    s_failed = 0;
    items(APPS, true);
    CHECK(yk_more_open(&s_screen, s_item, APPS, told, NULL));
    refresh();
    s_psram = s_held + YK_MORE_PSRAM_FLOOR + 200 * 1024;
    settle();
    int refused = 0;
    for (int i = 0; i < s.n; i++)
        for (int g = 0; g < GLYPHS; g++) refused += s.app[i].color && (s.app[i].tried & (1 << g)) && !s.app[i].ico[g].buf;
    CHECK(s.colour && refused > 0 && look() == 0);
    s_psram = s_held + 300 * 1024;  // what it leaves free is not there any more
    drag(-150, 70);
    for (int k = 0; k < 400 && s.colour; k++) tick_on();
    CHECK(!s.colour);
    s_psram = AMPLE;
    settle();
    CHECK(look() == 0);
    all_made(true);
    shut();
    s_what[0] = 0;
}

/** What the caller has it leave free (yk_more_psram_floor), the poses given back for it, and a page that went to one colour in
 *  colour again at its next opening (审 #4145, 12-24). In one colour it leaves YK_MORE_PSRAM_FLOOR_MONO. */
static void floors(void) {
    snprintf(s_what, sizeof(s_what), "what it leaves free");
    s_failed = 0;
    CHECK(!device(1200000));  // 1 MB left free: one colour
    yk_more_psram_floor(512u * 1024u);
    for (int i = 0; i < 20; i++) CHECK(device(1200000) && s_live_n == 0 && s_held == 0);
    CHECK(device_round(1200000, NULL));
    CHECK(!device(690000));    // too little even so: one colour ...
    CHECK(device(1200000));    // ... until it is opened again with enough
    s_held = s_poses = 236192;  // after a reconnect
    CHECK(device(900000 + 236192) && s_spared == 1 && s_poses == 0);
    size_t least = 0;
    for (size_t psram = 1000000; psram >= 600000; psram -= 50000) {
        const bool colour = device_round(psram, &least);
        CHECK(least >= (colour ? 400u : 200u) * 1024u);  // (its scratch, letters and marks beside the pictures)
    }
    // Out of plenty those of the other sizes too, as many as leave 1 MB (the bigger discs' masks aside)
    CHECK(device_round(1500000, &least) && least >= 1000u * 1024u);
    yk_more_psram_floor(0);  // as it was
    CHECK(!device(1200000) && device(1836340));
    s_what[0] = 0;
}

/** disc() and the in-use ring from the edges kept of their masks (0.3.10) as from the whole, every size, wherever a band cuts them:
 *  the whole one's formula here, blended pixel by pixel as blit() does. */
static void quarters(void) {
    enum { W = 140, H = 140 };
    static uint16_t got[W * H], want[W * H];
    items(4, true);
    CHECK(yk_more_open(&s_screen, s_item, 4, told, NULL));
    static const lv_opa_t OPA[] = {255, 254, 140, 107, 23, 3, 2};
    const uint32_t PAPER = lv_color_to_u16(lv_color_hex(YK_PAPER));
    for (int ring = 0; ring < 2; ring++)
        for (int h = ring ? 2 : 1; h < DISC_N; h++)
            for (int o = 0; o < 7; o++) {
                snprintf(s_what, sizeof(s_what), "%s %d at %d", ring ? "ring" : "disc", h, OPA[o]);
                const float k = (float)h / 40;  // (ring_in_use: r + 2k is its outer radius)
                for (int p = 0; p < W * H; p++) got[p] = want[p] = (uint16_t)PAPER;
                const int cx = 68 + o % 3, cy = 69 + o % 2;
                lv_draw_buf_t b = {.header = {LV_COLOR_FORMAT_RGB565, W, H, 2 * W}, .data_size = 2 * W * H, .data = (uint8_t *)got};
                // the band from 10, 20 on; drawn in three pieces
                for (int y = 0; y < H; y += 47) {
                    const lv_area_t buf = {10, 20, 10 + W - 1, 20 + H - 1}, clip = {10, 20 + y, 10 + W - 1, 20 + LV_MIN(y + 46, H - 1)};
                    lv_layer_t l = {&b, LV_COLOR_FORMAT_RGB565, buf, clip};
                    if (ring) ring_in_use(&l, cx + 10, cy + 20, h - 2 * k, k, OPA[o]);
                    else disc(&l, cx + 10, cy + 20, 2 * h, YK_SAGE, OPA[o]);
                }
                const uint16_t col = lv_color_to_u16(lv_color_hex(YK_SAGE));
                const float w = LV_MAX(1, lroundf(YK_APPS_RING_W * k));
                for (int y = 0; y < 2 * h; y++)
                    for (int x = 0; x < 2 * h; x++) {
                        const int px = cx - h + x, py = cy - h + y;
                        if (px < 0 || px >= W || py < 0 || py >= H || OPA[o] <= LV_OPA_MIN) continue;
                        const float d = hypotf(x + 0.5f - h, y + 0.5f - h), e = h + 0.5f - d;
                        const float in = LV_CLAMP(0.0f, h - w + 0.5f - d, 1.0f);
                        uint32_t v = ring ? (uint32_t)lroundf((LV_CLAMP(0.0f, e, 1.0f) - in) * 255) : e <= 0 ? 0 : e >= 1 ? 255 : (uint32_t)(e * 255);
                        if (!v) continue;
                        const bool full = OPA[o] >= LV_OPA_MAX;
                        uint16_t *q = &want[py * W + px];
                        if (!full) v = ring || v < 255 ? (v * OPA[o] + 128) >> 8 : v;
                        // a dimmed disc's solid middle: its colour over the paper, at the very opacity
                        if (!ring && v == 255 && !full) *q = blend565(col, *q, OPA[o]);
                        else *q = ring && v >= LV_OPA_MAX ? col : !ring && v == 255 ? col : blend565(col, *q, v);
                    }
                CHECK(!memcmp(got, want, sizeof(got)));
            }
    // a layer that is no RGB565: LVGL's circle
    uint8_t one[4 * 4] = {0};
    lv_draw_buf_t a8 = {.header = {LV_COLOR_FORMAT_A8, 4, 4, 4}, .data_size = 16, .data = one};
    lv_layer_t l = {&a8, LV_COLOR_FORMAT_A8, {0, 0, 3, 3}, {0, 0, 3, 3}};
    disc(&l, 2, 2, 4, YK_SAGE, 255);
    CHECK(s_rects == 1);
    // what they take, all of them at once
    shut();
    CHECK(yk_more_open(&s_screen, s_item, 4, told, NULL));
    size_t bytes = 0;
    for (int h = 1; h < DISC_N; h++) {
        const edge_t *q = disc_mask(h);
        CHECK(q);
        bytes += h * sizeof(edge_t) + q[h - 1].at + q[h - 1].to - q[h - 1].from;
    }
    CHECK(bytes < 13 * 1024);  // (every size there is; the quarters of them whole were 87 KB)
    s_what[0] = 0;
    shut();
}

int main(int argc, char **argv) {
    art(getenv("SQUARE") != NULL);
    if (argc > 1 && argv[1][0] == 'h') {  // `h`: the least at its hardest, 512 KB left free, by how many apps and their names
        yk_more_psram_floor(512u * 1024u);
        static const int N[] = {20, 21, 30, 32, YK_MORE_MAX};
        for (int k = 0; k < 10; k++) {
            size_t lo = 512u * 1024u, hi = 2000000;
            for (; hi - lo > 200;) {
                const size_t at = (lo + hi) / 2;
                *(hardest(N[k / 2], k % 2, at, NULL) ? &hi : &lo) = at;
            }
            printf("%d apps, %s names: %zu\n", N[k / 2], k % 2 ? "long" : "short", hi);
        }
        return 0;
    }
    if (argc > 1) {  // the least PSRAM with which the device's page stays in colour (not a check: said for the notes)
        size_t lo = 1200000, hi = 3000000;
        // `x`: as it opens; `x r`: every app brought to the middle too; a third: with 512 KB left free
        if (argc > 3) yk_more_psram_floor(512u * 1024u), lo = 500000;
        for (; hi - lo > 1000;) {
            const size_t at = (lo + hi) / 2;
            *((argc > 2 && argv[2][0] == 'r' ? device_round(at, NULL) : device(at)) ? &hi : &lo) = at;
        }
        printf("%zu\n", hi);
        return 0;
    }
    snprintf(s_what, sizeof(s_what), "三号机 12-24");
    CHECK(!device(1200000));  // as it restarted (1,393,900 then: its discs' masks took 190 KB more): in one colour, and there
    CHECK(device(1836340));   // three minutes later: in colour
    one_without();
    late_mono();
    floors();
    photo_and_a_word();
    marks_go_first();
    given_back();
    mono_short();
    quarters();
    for (int k = 0; k < 2 * KINDS; k++) CHECK(kind(k) == 0);
    int all = 0;
    for (int k = 0; k < KINDS; k++) all += every_failure(k, 1, false), every_failure(k, 3, false), every_failure(k, 0, true);
    printf("yk_more page: %d allocations, each failing alone, with the two after it, and with all after it\n", all);
    s_direct_ok = false;  // and drawn through LVGL throughout
    for (int k = 0; k < KINDS; k++) CHECK(kind(k) == 0);
    CHECK(s_sent > 0);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
