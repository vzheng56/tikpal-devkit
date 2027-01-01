// 「我的应用」 (yk_more.h): one drawing object over the screen. The honeycomb's place, sizes and touches are pure
// (yk_more_logic.c); this draws the apps the band shows (each skipped when the area being drawn does not reach it),
// follows a drag, and moves an app to the middle: the nearest when a drag lets go, the one tapped.
// Autofocus (docs/delivery/2026-10-26-more-autofocus.md), Apple Watch's way: each app's size, light and a halo go by
// how far it is from the middle on the screen, every frame of a drag; the nearest one is the focus as it is dragged
// (its name below follows). At rest it looks as before. Eight sizes of first characters and icons (the four at rest
// for every app, the four between them only for those near the middle).
//
// A frame only lays masks (A8, coloured as they are drawn, as party-play does): the discs by diameter, made here and
// shared by the apps and the marks; each app's first character at each of its four sizes and the three lines of
// words, drawn once onto a hidden canvas. The masks are blended straight into the band being drawn: through
// lv_draw_image each cost ~80 us a call, ~150 calls a frame. Drawing them as shapes and text every frame took ~65 ms
// a frame on the device; a frame of the whole band with nothing on it takes ~26 ms, nearly all of it sending (24 lines
// at a time). So what a move or a drag redraws is each app's box, where it was and where it is now: the paper between
// them is not sent again.
#include "yk_more.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "board_direct.h"
#include "cjk_font.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "yk_apps_logic.h"
#include "yaykit_ui.h"
#include "yk_more_logic.h"
#include "yk_round.h"
#include "yk_ui_priv.h"
#include "yk_words.h"

static const char *TAG = "yk_more";

#define FRAME_MS 16
#define DEV_DRAG_MS 300  // yk_more_drag(): as quick a drag as a finger's
#define DISC_N 64        // disc masks by diameter / 2: even diameters up to 126 (the middle one, 116, and its halo)
#define GLYPHS YK_MORE_GLYPHS  // the first character's sizes (yk_more_size_class, yk_more_glyph_px)
#define PREP_US 8000     // an idle tick makes first characters for this long at most (all made in about a second)
#define BOXES_MAX 24     // more apps shown than this: the band is redrawn in strips (LVGL keeps 32 areas a frame)
#ifdef CONFIG_YK_BOARD_LCD_BUFFER_LINES
#define STRIP CONFIG_YK_BOARD_LCD_BUFFER_LINES  // what the display draws at a time
#else
#define STRIP 24
#endif
// The band the apps are drawn in: from their topmost centre less the biggest one's radius, down to the rim band.
#define BAND_TOP (YK_MORE_TOP - YK_MORE_SIZE_0 / 2 - 4)
#define BAND_BOTTOM (YK_CY + YK_R_BAND)

static const int GLYPH_PX[GLYPHS] = {36, 32, 28, 24, 22, 20, 18, 16};  // fonts Yay already has (no new size)
#define PANEL_LIT 0x3C4439  // autofocus: the middle one's disc, a shade lighter than YK_PANEL
_Static_assert(GLYPHS == YK_MORE_GLYPHS, "an icon size for each first character's");

/** A coverage mask (A8) cropped to its ink, and where it goes: its top left from where it is placed. */
typedef struct {
    lv_draw_buf_t *buf;
    int16_t dx, dy;
    bool tile;  // (Yay 0.3.4) an icon in colour composited onto its disc ahead: opaque RGB565, copied (blit_tile)
} mask_t;

/** A row of a mask's top left quarter, h x h (the lower half is the upper one mirrored, the right the left): the pixels
 *  that are kept, from..to-1. Before them there is nothing; a disc is solid from `to` on (h: nowhere), a ring empty. */
typedef struct {
    uint8_t from, to;
    uint16_t at;  // where the first one's coverage is, in the bytes after the h rows
} edge_t;
#define EDGE_INK 1024  // the most a mask keeps (the biggest ring some 600), else there is none

typedef struct {
    char slug[32];
    char name[48];
    char first[5];
    yk_more_where_t where;
    bool current, preview;
    bool update;           // in a slot with a newer version (0.1.12): the coral dot
    bool recommended;      // to download and recommended (0.3.4 第 5 份): 推荐 · 约 40 秒 below its name
    uint32_t bytes;        // to download: its size and how long it would take (yk_more_state_line)
    int eta_s;
    mask_t glyph[GLYPHS];  // its first character at each size: made when first wanted, or while nothing moves
    uint8_t tried;         // bit g: glyph[g] (or ico[g]) made, or it could not be (no font, no memory): not tried again
    const uint8_t *icon;   // the caller's A8 64 x 64 (NULL: the first character), and its four sizes, made as the
    uint32_t icon_color;   // first characters are (yk_more_icon_px)
    const uint8_t *color;  // the caller's RGB565A8 64 x 64 (Yay 0.3.4; NULL: none): ico[] are made of it in colour
    bool builtin;          // `icon` is for a page in one colour alone (yk_more_item_t.icon_builtin)
    mask_t ico[GLYPHS];    // A8 masks, or RGB565A8 pictures while the page is in colour (s.colour)
    lv_area_t box, next;   // its box as it is drawn now (boxed: shown), and as it will be (is)
    bool boxed, is;
    int16_t cx, cy;        // this frame (worked out once a frame, not for each band of it)
    float size;
    lv_opa_t opa;
    float lit;             // 1 in the middle, to 0 half a step away (yk_more_lit): the halo and the lighter disc
    bool shown;
} app_t;

static struct {
    lv_obj_t *root;
    lv_obj_t *canvas;            // hidden: the first characters and the lines are drawn onto it once, as masks
    lv_timer_t *timer;
    app_t *app;                  // PSRAM, n of them (so is all that is big: internal RAM is Wi-Fi's and TLS's)
    int n, focus;
    int from;                    // the middle one before a move: the sizes go from its to focus's
    float k;                     // how far the move is (yk_more_ease); 1 at rest
    float ox, oy;                // the honeycomb's origin from the middle
    float ax, ay, bx, by;        // a move: from, to
    uint32_t t0;
    bool moving;
    bool pressed, dragging, dragged;
    lv_point_t press_at;
    yk_tap_t tap;  // a tap is down and up on the same app (0.1.18)
    float press_ox, press_oy;
    bool dev_drag;               // yk_more_drag(): a finger's drag played by the timer
    int dev_dx, dev_dy;
    bool shaking;                // the middle one, coming soon, tapped: it shakes a little (since t0)
    bool prep;                   // first characters still to make while nothing moves
    edge_t **disc;               // PSRAM, DISC_N: a disc's edge by diameter / 2 (disc_mask), when first drawn
    lv_draw_buf_t **arrow;       // PSRAM, DISC_N: the download mark's arrow, by its app's diameter / 2
    float *icon_tmp;             // PSRAM: the scratch both kinds of icon are scaled with (made when the first is), and
                                 // yk_more_icon_scale_rgb565a8's picture
    uint8_t *icon_px;            // PSRAM: yk_more_icon_scale's picture (with the first in one colour, not one in colour)
    bool colour;                 // the icons in colour (yk_more_items_colour), until there is no room for them
    uint8_t *planes;             // PSRAM: yk_more_icon_scale_rgb565a8's other scratch (with the first)
    size_t icon_bytes;           // the icon pictures (ico[]) now: YK_MORE_ICONS_BUDGET at most
    mask_t line[2];              // the middle one's name, and where it is: above the honeycomb (0.1.18)
    uint8_t line_opa[2];         // ... as they are drawn now (yk_more_fade): a new name fades in, a drag dims them
    uint32_t fade_at;            // the tick they were last faded at
    const lv_font_t *glyph_font[GLYPHS];
    const lv_font_t *name_font, *state_font;
    char name[96], state[64];
    yk_more_cb_t cb;
    void *ctx;
    int64_t opened_us;
    bool first_frame;
    int64_t refr_us;
} s;

// In PSRAM where the firmware allows it (as yk_yay.c's state): 0.3.4 made it 12 bytes bigger, internal RAM stays as it
// was (固件总策划 12-02); written once a frame at most.
EXT_RAM_BSS_ATTR static yk_more_stats_t s_stats;
EXT_RAM_BSS_ATTR static size_t s_floor;  // yk_more_psram_floor's, kept across opens; 0: YK_MORE_PSRAM_FLOOR
static yk_more_focus_cb_t s_focus_cb;  // yk_more_on_focus(): another app came to the middle
static void *s_focus_ctx;
static uint8_t s_halo_opa = YK_MORE_HALO_OPA;  // yk_more_dev_halo() changes it for the comparison pictures
static int64_t s_frame_sum_us;
// Where a frame's time goes (Yay 0.3.4): this frame's, µs, and the moving frames' sums (yk_more_stats_t). In PSRAM
// where the firmware allows it, as s_stats: internal RAM as it was.
EXT_RAM_BSS_ATTR static int s_layout_us, s_render_us, s_disc_us, s_icon_us, s_wait_us, s_flush_us;
EXT_RAM_BSS_ATTR static int64_t s_layout_sum, s_render_sum, s_disc_sum, s_icon_sum, s_wait_sum, s_flush_sum;
EXT_RAM_BSS_ATTR static int64_t s_render_t0, s_wait_t0, s_flush_t0, s_ready_us;
static int s_bands, s_px, s_draw_us;            // this frame's
static int64_t s_bands_sum, s_px_sum, s_draw_sum;  // the moving frames
// Inside LVGL's rendering (B-043, yk_more_frame_stats_t): this frame's, the moving frames' sums, the slowest's. PSRAM.
EXT_RAM_BSS_ATTR static int64_t s_band_t0, s_obj_t0, s_post_t0, s_bitmap_t0;
EXT_RAM_BSS_ATTR static int s_pre_us, s_bg_us, s_post_us, s_bitmap_us;
EXT_RAM_BSS_ATTR static int64_t s_pre_sum, s_bg_sum, s_post_sum, s_bitmap_sum;
EXT_RAM_BSS_ATTR static yk_more_frame_stats_t s_fstats;
// B-043's line (BOSS-2 12-05): the moving frames by their time, and the slow ones as they came (yk_more_frame_hist)
EXT_RAM_BSS_ATTR static uint32_t s_hist[YK_MORE_HIST_MS];
EXT_RAM_BSS_ATTR static yk_more_slow_t s_slow[YK_MORE_SLOW_MAX];
EXT_RAM_BSS_ATTR static int s_slow_n;

// B-043 (Yay 0.3.4): while the honeycomb moves, the page draws its frames straight into the display's band and sends
// them itself (board_direct.h), not through LVGL's refresh. What a frame changed is kept here as areas, as LVGL's
// invalidations were; the first frame sends all of the page's band and lines. PSRAM: internal RAM as it was.
#define DIRECT_RECTS 80
#define DIRECT_CHUNKS 64
#define DIRECT_LINGER_MS 400  // still this long after it stopped: LVGL draws again (the whole screen, once)
typedef struct { int16_t x, y, w, h; } chunk_t;
EXT_RAM_BSS_ATTR static struct {
    bool off;                     // yk_more_dev_direct(0): through LVGL as before (on by default)
    bool on;                      // board_direct_begin()'d
    bool drawing;                 // a direct frame is being drawn: no LVGL drawing calls
    bool all;                     // the next frame sends the whole band and the lines
    int n;                        // areas changed since the last frame
    lv_area_t rect[DIRECT_RECTS];
    chunk_t chunk[DIRECT_CHUNKS];
    uint32_t still_at;            // lv_tick when it was last seen still (0: moving)
    edge_t *ring[DISC_N];         // the in-use ring's mask by its outer radius, made when first drawn
    lv_draw_buf_t buf;            // the half being drawn, as a layer
    lv_layer_t layer;
    int frames, begins, ends, fails;
} s_dir;

static int glyph_w(uint32_t cp, void *ctx) { return lv_font_get_glyph_width((const lv_font_t *)ctx, cp, 0); }


// ---------------------------------------------------------------- masks

/** Half a disc's diameter as it is drawn: an even number of pixels (its centre on a pixel corner), masks there are for. */
static int disc_half(float diameter) {
    const int h = (int)lroundf(diameter / 2);
    return h < 1 ? 1 : h >= DISC_N ? DISC_N - 1 : h;
}
/** The row (or column) of a quarter that is y of the whole (0 .. 2h - 1): the lower half is the upper one mirrored. */
static inline int quarter_at(int y, int h) { return y < h ? y : 2 * h - 1 - y; }

static inline const uint8_t *edge_ink(const edge_t *q, int h, int row) { return (const uint8_t *)(q + h) + q[row].at - q[row].from; }

/** The edge of a disc 2h across, or of a ring that big, `w` wide (0: the disc). Kept so (Yay 0.3.10): whole masks of the
 *  discs were 252 KB the page held, quarters 60 to 90, nearly all of it 255s; a photo on the clock face and one word
 *  said (yay_mic.c's 192 KB) left 858 KB, and the page went to one colour as it was dragged. NULL: no memory. */
static __attribute__((noinline)) edge_t *edge_mask(int h, float w) {
    edge_t *row = (edge_t *)(s.disc + 2 * DISC_N);  // the scratch after the tables (yk_more_open)
    uint8_t *ink = (uint8_t *)(row + h);
    int n = 0;
    for (int y = 0; y < h; y++) {
        const int at = n;
        int x = 0, from = 0;
        for (; x < h; x++) {
            const float d = hypotf(h - 1 - x + 0.5f, h - 1 - y + 0.5f), e = h + 0.5f - d;
            uint8_t v;
            if (w > 0) v = (uint8_t)lroundf((LV_CLAMP(0.0f, e, 1.0f) - LV_CLAMP(0.0f, h - w + 0.5f - d, 1.0f)) * 255);
            else v = e <= 0 ? 0 : e >= 1 ? 255 : (uint8_t)(e * 255);
            if (w > 0 ? n > at && !v : v == 255) break;  // inside the ring; the disc's solid middle
            if (!v) continue;
            if (n == at) from = x;
            if (n == EDGE_INK) return NULL;
            ink[n++] = v;
        }
        row[y] = (edge_t){(uint8_t)(n > at ? from : x), (uint8_t)x, (uint16_t)at};
    }
    const size_t bytes = h * sizeof(edge_t) + n;
    edge_t *q = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    return q ? memcpy(q, row, bytes) : NULL;
}
static const edge_t *disc_mask(int h) { return s.disc[h] ? s.disc[h] : (s.disc[h] = edge_mask(h, 0)); }

/** Distance from (px, py) to the segment a-b. */
static float to_segment(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay, ll = vx * vx + vy * vy;
    float t = ll > 0 ? ((px - ax) * vx + (py - ay) * vy) / ll : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * vx, py - ay - t * vy);
}

/** The download mark's arrow for an app of diameter 2h (yk_draw_download_mark's three round-ended lines), centred
 *  on the mark: its box is 2E square, the mark's centre on its middle pixel corner. */
static const lv_draw_buf_t *arrow_mask(int h) {
    if (h < 1 || h >= DISC_N) return NULL;
    if (s.arrow[h]) return s.arrow[h];
    const float k = (float)h / YK_MARK_DISC_R, w = 2.4f * k / 2;
    const int E = (int)ceilf(5 * k + w + 1);
    lv_draw_buf_t *b = lv_draw_buf_create(2 * E, 2 * E, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    if (!b) return NULL;
    const uint32_t st = b->header.stride;
    for (int y = 0; y < 2 * E; y++)
        for (int x = 0; x < 2 * E; x++) {
            const float px = x + 0.5f - E, py = y + 0.5f - E;
            float d = to_segment(px, py, 0, -5 * k, 0, 3 * k);
            d = fminf(d, to_segment(px, py, -4 * k, 0, 0, 4 * k));
            d = fminf(d, to_segment(px, py, 0, 4 * k, 4 * k, 0));
            const float e = w + 0.5f - d;
            b->data[y * st + x] = e <= 0 ? 0 : e >= 1 ? 255 : (uint8_t)(e * 255);
        }
    return s.arrow[h] = b;
}

/** `str` in `font` onto the canvas, centred in a box `w` wide and a line tall, kept as a mask cropped to its ink;
 *  dx, dy: the crop's top left from the box's top middle. False with nothing to show (or no memory). Not while the
 *  screen is being drawn (from a timer or an input event). */
static bool text_mask(const char *str, const lv_font_t *font, int w, mask_t *out) {
    if (out->buf) lv_draw_buf_destroy(out->buf);
    *out = (mask_t){0};
    if (!font || !str || !str[0] || !s.canvas) return false;
    const int h = lv_font_get_line_height(font);
    lv_draw_buf_t *tmp = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    if (!tmp) return false;
    lv_draw_buf_clear(tmp, NULL);
    lv_canvas_set_draw_buf(s.canvas, tmp);
    lv_layer_t layer;
    lv_canvas_init_layer(s.canvas, &layer);
    const lv_area_t a = {0, 0, w - 1, h - 1};
    yk_draw_text(&layer, str, font, 0xFFFFFF, LV_OPA_COVER, &a);
    lv_canvas_finish_layer(s.canvas, &layer);
    const uint32_t st = tmp->header.stride;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (tmp->data[y * st + x]) x0 = LV_MIN(x0, x), y0 = LV_MIN(y0, y), x1 = LV_MAX(x1, x), y1 = LV_MAX(y1, y);
    lv_draw_buf_t *b = x1 >= 0 ? lv_draw_buf_create(x1 - x0 + 1, y1 - y0 + 1, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO) : NULL;
    if (b) {
        for (int y = y0; y <= y1; y++) memcpy(b->data + (y - y0) * b->header.stride, tmp->data + y * st + x0, x1 - x0 + 1);
        *out = (mask_t){.buf = b, .dx = (int16_t)(x0 - w / 2), .dy = (int16_t)y0};
    }
    lv_draw_buf_destroy(tmp);
    return b != NULL;
}

/** App i's first character at size g, made once. */
static const mask_t *glyph_mask(int i, int g, bool make) {
    app_t *a = &s.app[i];
    if (a->glyph[g].buf || (a->tried & (1 << g)) || !make) return a->glyph[g].buf ? &a->glyph[g] : NULL;
    a->tried |= 1 << g;
    text_mask(a->first, s.glyph_font[g], 2 * GLYPH_PX[g], &a->glyph[g]);
    return a->glyph[g].buf ? &a->glyph[g] : NULL;
}

static void icon_held(int delta);

/** Room for a picture of `bytes` with PSRAM as it is now, `floor` of it left free. */
static bool room_over(size_t bytes, size_t floor) {
    return yk_more_icon_room(s.icon_bytes, bytes, heap_caps_get_free_size(MALLOC_CAP_SPIRAM), floor);
}
/** What the page's icons leave free: the caller's (yk_more_psram_floor); in one colour, small as they are, less of it
 *  (Yay 0.3.10: they left nothing: 132,856 bytes on 三号机 12-24 as it was dragged about). */
static size_t floor_colour(void) { return s_floor ? s_floor : YK_MORE_PSRAM_FLOOR; }
static size_t floor_mono(void) { return LV_MIN(floor_colour(), YK_MORE_PSRAM_FLOOR_MONO); }
/** Room for one of `bytes` drawn as the page is now, nothing given back for it. */
static bool room_now(size_t bytes) { return room_over(bytes, s.colour ? floor_colour() : floor_mono()); }
/** ... and for one of a size not drawn now, made ahead (up to 0.6 MB of them): only out of plenty, whatever the caller has
 *  the page leave. The others' next picture or pack has to fit beside the page left open (Yay 0.3.10). */
static bool room_ahead(size_t bytes) { return room_over(bytes, LV_MAX(floor_colour(), YK_MORE_PSRAM_FLOOR)); }

/** App i's icon at size g (yk_more_icon_px), cropped to its ink: dx, dy its top left from the disc's centre. The far
 *  sizes (Yay 0.3.4, 固件总策划 12-03) composited onto the disc in its colour ahead, as blit() drew it there at rest,
 *  RGB565, copied (blit_tile) while there is room for it; else, and the near ones, an A8 mask blended in its colour. */
static __attribute__((noinline)) bool icon_mask(const app_t *app, int g, mask_t *out) {
    const uint8_t *icon = app->icon;
    *out = (mask_t){0};
    // Each looked at on its own (Yay 0.3.10): one in colour before it (icon_colour_mask) made icon_tmp and not icon_px,
    // and the page in one colour from then on (go_mono) drew into NULL (三号机, 12-24). One had without the other stays,
    // for the next icon to use.
    if (!s.icon_tmp) s.icon_tmp = heap_caps_malloc(YK_MORE_ICON_TMP * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s.icon_px) s.icon_px = heap_caps_malloc(YK_MORE_ICON_MAX * YK_MORE_ICON_MAX, MALLOC_CAP_SPIRAM);
    if (!s.icon_tmp || !s.icon_px) return false;
    const int n = yk_more_icon_px(g);
    yk_more_icon_scale(icon, n, s.icon_px, s.icon_tmp);
    int x0 = n, y0 = n, x1 = -1, y1 = -1;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (s.icon_px[y * n + x]) x0 = LV_MIN(x0, x), y0 = LV_MIN(y0, y), x1 = LV_MAX(x1, x), y1 = LV_MAX(y1, y);
    if (x1 < 0) return false;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    const bool tile = yk_more_class_tile(g) && app->where != YK_MORE_SOON && room_over((size_t)w * h * 2 + 64, floor_colour());
    lv_draw_buf_t *b = lv_draw_buf_create(w, h, tile ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    if (!b) return false;
    if (tile) {
        const bool cloud = app->where == YK_MORE_CLOUD && !app->current;  // dimmed to download, as draw_app
        const uint32_t c = cloud ? yk_rim_mix(app->icon_color, YK_PANEL, YK_MORE_CLOUD_OPA) : app->icon_color;
        yk_more_tile_a8(s.icon_px, n, x0, y0, w, h, lv_color_to_u16(lv_color_hex(c)), lv_color_to_u16(lv_color_hex(YK_PANEL)),
                        lv_color_to_u16(lv_color_hex(YK_PAPER)), yk_more_class_opa(g), b->data, b->header.stride);
    } else {
        for (int y = y0; y <= y1; y++) memcpy(b->data + (y - y0) * b->header.stride, s.icon_px + y * n + x0, w);
    }
    *out = (mask_t){.buf = b, .dx = (int16_t)(x0 - n / 2), .dy = (int16_t)(y0 - n / 2), .tile = tile};
    icon_held((int)b->data_size);
    return true;
}

/** The icon pictures' bytes now, and the most they held (yk_more_stats). */
static void icon_held(int delta) {
    s.icon_bytes = (size_t)((int)s.icon_bytes + delta);
    const int kb = (int)((s.icon_bytes + 1023) / 1024);
    if (kb > s_stats.icon_kb) s_stats.icon_kb = kb;
}

static void ico_free(app_t *a, int g) {
    if (!a->ico[g].buf) return;
    icon_held(-(int)a->ico[g].buf->data_size);
    lv_draw_buf_destroy(a->ico[g].buf);
    a->ico[g] = (mask_t){0};
}

/** The marks' masks made as they were first drawn (the download arrows, the in-use rings: one each size passed, 23 KB of
 *  them after a long drag), given back: made again as they are drawn. False: none. Between frames. */
static bool marks_free(void) {
    bool had = false;
    for (int h = 0; h < DISC_N; h++) {
        had |= s.arrow[h] || s_dir.ring[h];
        if (s.arrow[h]) lv_draw_buf_destroy(s.arrow[h]), s.arrow[h] = NULL;
        heap_caps_free(s_dir.ring[h]), s_dir.ring[h] = NULL;
    }
    return had;
}

/** Room for a picture of `bytes` drawn now: out of plenty (room_ahead), what is not needed now given back for it; with
 *  nothing more to give back, down to what the page leaves the others at the least (room_now), the marks' masks
 *  (marks_free) last. Given back first: the buddies' poses no screen shows (after a reconnect some 240 KB more of them
 *  than before it: the page had colour or not by what the buddy had just done, 一号机 12-24); then this page's own, the
 *  farthest from the middle first (their sizes but the one they are drawn at: made again when they come near; a page
 *  dragged about held on to every size it had passed). */
static __attribute__((noinline)) bool icon_room(size_t bytes) {
    for (;;) {
        if (room_ahead(bytes)) return true;
        const size_t poses = yk_yay_spare();  // up to eight pictures of 60 to 140 KB, kept in case (Yay 0.3.10)
        if (poses) {
            ESP_LOGI(TAG, "%u KB of the buddies' poses given back for the icons", (unsigned)(poses / 1024));
            continue;
        }
        int far = -1;
        float fd = -1;
        for (int i = 0; i < s.n; i++) {
            const int now = yk_more_size_class(yk_more_size(yk_more_apart(i, s.focus)));
            for (int g = 0; g < GLYPHS; g++)
                if (g != now && s.app[i].ico[g].buf && yk_more_apart(i, s.focus) > fd) far = i, fd = yk_more_apart(i, s.focus);
        }
        if (far < 0) return room_now(bytes) || (marks_free() && room_now(bytes));
        const int now = yk_more_size_class(yk_more_size(fd));
        for (int g = 0; g < GLYPHS; g++)
            if (g != now && s.app[far].ico[g].buf) ico_free(&s.app[far], g), s.app[far].tried &= (uint8_t)~(1 << g);
    }
}

/** App i's icon in colour at size g (Yay 0.3.4): scaled (yk_more_icon_scale_rgb565a8), cropped to its ink, as LVGL's
 *  RGB565A8 (colours, then the alpha plane at half the stride). False without room for it (`evict`: after giving back
 *  what is not needed now, icon_room; else as it is) or memory; looked at before it is scaled (a few ms). */
static __attribute__((noinline)) bool icon_colour_mask(const app_t *app, int g, bool evict, mask_t *out) {
    const uint8_t *icon = app->color;
    *out = (mask_t){0};
    const size_t most = (size_t)yk_more_icon_px(g) * yk_more_icon_px(g) * 3 + 64;  // before it is cropped
    if (evict ? !icon_room(most) : !room_ahead(most)) return false;
    if (!s.icon_tmp) s.icon_tmp = heap_caps_malloc(YK_MORE_ICON_TMP * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s.planes) s.planes = heap_caps_malloc(YK_MORE_COLOR_PLANES, MALLOC_CAP_SPIRAM);
    if (!s.icon_tmp || !s.planes) return false;
    const int n = yk_more_icon_px(g);
    uint8_t *px = (uint8_t *)s.icon_tmp;  // scaled into its own scratch (0.3.10: a block of 21 KB of its own before)
    yk_more_icon_scale_rgb565a8(icon, n, px, s.icon_tmp, s.planes);
    const uint8_t *alpha = px + 2 * n * n;
    int x0 = n, y0 = n, x1 = -1, y1 = -1;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (alpha[y * n + x]) x0 = LV_MIN(x0, x), y0 = LV_MIN(y0, y), x1 = LV_MAX(x1, x), y1 = LV_MAX(y1, y);
    if (x1 < 0) return false;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    // The far sizes (固件总策划 12-03): composited onto the disc ahead, as it is drawn at rest there, RGB565 (a third
    // less), copied as it is drawn (blit_tile); the near ones (lit, the middle one) RGB565A8, blended (blit_colour).
    const bool tile = yk_more_class_tile(g) && app->where != YK_MORE_SOON;
    lv_draw_buf_t *b = lv_draw_buf_create(w, h, tile ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_RGB565A8, LV_STRIDE_AUTO);
    if (!b) return false;
    const uint32_t st = b->header.stride;
    if (tile) {
        const bool cloud = app->where == YK_MORE_CLOUD && !app->current;  // dimmed to download, as draw_app
        yk_more_tile_rgb565(px, n, x0, y0, w, h, lv_color_to_u16(lv_color_hex(YK_PANEL)),
                            lv_color_to_u16(lv_color_hex(YK_PAPER)), yk_more_class_opa(g),
                            cloud ? YK_MORE_CLOUD_OPA : 255, b->data, st);
    } else {
        uint8_t *ba = b->data + st * h;
        for (int y = 0; y < h; y++) {
            memcpy(b->data + y * st, px + 2 * ((y + y0) * n + x0), 2 * w);
            memcpy(ba + y * (st / 2), alpha + (y + y0) * n + x0, w);
        }
    }
    *out = (mask_t){.buf = b, .dx = (int16_t)(x0 - n / 2), .dy = (int16_t)(y0 - n / 2), .tile = tile};
    icon_held((int)b->data_size);
    return true;
}

/** No room for the icons in colour (icon_room): all of the page in one colour from now on, never half and half
 *  (固件总策划 12-02). The colour pictures given back; the A8 masks made as the first characters are. */
static __attribute__((noinline)) void go_mono(void) {
    s.colour = false;
    s_stats.colour = 0, s_stats.mono_why = 1;
    for (int i = 0; i < s.n; i++) {
        for (int g = 0; g < GLYPHS; g++) ico_free(&s.app[i], g);
        s.app[i].tried = 0;
    }
    heap_caps_free(s.planes);
    s.planes = NULL;
    ESP_LOGW(TAG, "in one colour: no room for the icons in colour (%u KB held, %u KB of PSRAM free)",
             (unsigned)(s.icon_bytes / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    s.prep = true;
    if (s.timer) lv_timer_resume(s.timer);
}

/** Its one-colour icon as the page draws it now: none on a page in colour when it is not for one
 *  (yk_more_item_t.icon_builtin): its first character there, as one with no icon; in one colour (go_mono too) its icon. */
static inline const uint8_t *mono_icon(const app_t *a) { return s.colour && a->builtin ? NULL : a->icon; }

/** The size app i is drawn at where it stands. */
static int size_now(int i) { return yk_more_size_class(yk_more_size(yk_more_apart(i, s.focus))); }
/** App i's size g needs nothing more: made, or tried (no room, no memory, no font). But the size its icon is drawn at now
 *  is tried again: there was no room for it ahead (Yay 0.3.10: it stayed scaled from its 64 x 64 where it came to rest). */
static bool made_up(int i, int g) {
    const app_t *a = &s.app[i];
    const bool icon = (s.colour && a->color) || mono_icon(a);
    return (a->tried & (1 << g)) && !(icon && !a->ico[g].buf && g == size_now(i));
}

/** What goes on app i's disc at size g: its icon, else its first character; made once. */
static const mask_t *face_mask(int i, int g, bool make) {
    app_t *a = &s.app[i];
    if (s.colour && a->color) {  // Yay 0.3.4
        if (a->ico[g].buf || !make) return a->ico[g].buf ? &a->ico[g] : NULL;
        // The size it is drawn at now is made whatever it takes (those not needed now given back, else all of the page
        // in one colour); another only while there is room, tried once (again when it is the size drawn).
        const bool now = g == size_now(i);
        if (!now && (a->tried & (1 << g))) return NULL;
        a->tried |= 1 << g;
        if (icon_colour_mask(a, g, now, &a->ico[g])) return &a->ico[g];
        if (!now) return NULL;
        go_mono();
        return face_mask(i, g, make);
    }
    if (!mono_icon(a)) return glyph_mask(i, g, make);
    if (a->ico[g].buf || !make || made_up(i, g)) return a->ico[g].buf ? &a->ico[g] : NULL;
    a->tried |= 1 << g;
    // As in colour: the size it is drawn at now, those not needed now given back for it; another while there is room.
    const bool now = g == size_now(i);
    const size_t most = (size_t)yk_more_icon_px(g) * yk_more_icon_px(g) + 64;
    if ((now ? icon_room(most) : room_ahead(most)) && icon_mask(a, g, &a->ico[g])) return &a->ico[g];
    if (!now) return NULL;  // (from its 64 x 64 on the way: draw_app)
    a->icon = NULL;  // no memory for it: the first character from now on, at every size
    a->tried = 0;
    return glyph_mask(i, g, make);
}

/** While nothing moves: the icons and first characters not made yet, nearest the middle one first (each app's size
 *  now first, then its others), PREP_US at most. False once all are made. */
static bool prep_step(void) {
    const int64_t until = esp_timer_get_time() + PREP_US;
    int order[YK_MORE_MAX];
    float d[YK_MORE_MAX];
    for (int i = 0; i < s.n; i++) {
        d[i] = yk_more_apart(i, s.focus);
        int j = i;
        for (; j > 0 && d[order[j - 1]] > d[i]; j--) order[j] = order[j - 1];
        order[j] = i;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < s.n; k++) {
            const int i = order[k], now = yk_more_size_class(yk_more_size(d[i]));
            for (int g = pass ? 0 : now; g <= (pass ? GLYPHS - 1 : now); g++) {
                if (made_up(i, g)) continue;
                // The in-between sizes only for those near the middle: the others pass them only on the way there.
                if (pass && !yk_more_class_at_rest(g) && d[i] > YK_MORE_NEAR) continue;
                if (esp_timer_get_time() >= until) return true;
                face_mask(i, g, true);
            }
        }
    return false;
}

/** a and b's overlap into out; false when they do not. */
static inline __attribute__((always_inline)) bool overlap(lv_area_t *out, const lv_area_t *a, const lv_area_t *b) {
    out->x1 = LV_MAX(a->x1, b->x1), out->y1 = LV_MAX(a->y1, b->y1);
    out->x2 = LV_MIN(a->x2, b->x2), out->y2 = LV_MIN(a->y2, b->y2);
    return out->x1 <= out->x2 && out->y1 <= out->y2;
}

static bool clipped(const lv_layer_t *layer, const lv_area_t *a) {
    const lv_area_t *clip = &layer->_clip_area;
    return a->x2 < clip->x1 || a->x1 > clip->x2 || a->y2 < clip->y1 || a->y1 > clip->y2;
}

/** A mask (an lv_draw_buf_t or lv_image_dsc_t, w x h) with its top left at (x0, y0), in colour c; nothing where the
 *  area being drawn is not. */
// Inlined into each caller, as it was into blit() alone before 0.3.4: no path of the drawing gets deeper.
static inline __attribute__((always_inline)) void blit_src(lv_layer_t *layer, const void *src, int w, int h, int x0,
                                                          int y0, uint32_t c, lv_opa_t opa) {
    const lv_area_t a = {x0, y0, x0 + w - 1, y0 + h - 1};
    if (!src || opa <= LV_OPA_MIN || clipped(layer, &a)) return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = src;
    d.opa = opa;
    d.recolor = lv_color_hex(c);  // an A8 image is drawn in its recolour
    lv_draw_image(layer, &d, &a);
}

/** fg over bg at alpha a (0-255), RGB565: red and blue with 6 bits of alpha, green with 8. */
static inline uint16_t blend565(uint16_t fg, uint16_t bg, uint32_t a) { return yk_more_blend565(fg, bg, a); }

/** The same, blended straight into the band being drawn when it is the display's (RGB565): its earlier draw tasks
 *  are done by now (LVGL without an OS draws each as it is added), and LVGL's image drawing is what costs. */
static void blit(lv_layer_t *layer, const lv_draw_buf_t *b, int x0, int y0, uint32_t c, lv_opa_t opa) {
    if (!b || opa <= LV_OPA_MIN) return;
    lv_draw_buf_t *db = layer->draw_buf;
    if (!db || db->header.cf != LV_COLOR_FORMAT_RGB565) {  // a snapshot, say
        blit_src(layer, b, (int)b->header.w, (int)b->header.h, x0, y0, c, opa);
        return;
    }
    const lv_area_t a = {x0, y0, x0 + (int)b->header.w - 1, y0 + (int)b->header.h - 1};
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const uint16_t col = lv_color_to_u16(lv_color_hex(c));
    const bool full = opa >= LV_OPA_MAX;
    const int w = lv_area_get_width(&in);
    const uint32_t mst = b->header.stride, dst = db->header.stride;
    for (int y = in.y1; y <= in.y2; y++) {
        uint16_t *d = (uint16_t *)(db->data + (y - layer->buf_area.y1) * dst) + (in.x1 - layer->buf_area.x1);
        const uint8_t *m = b->data + (y - y0) * mst + (in.x1 - x0);
        for (int x = 0; x < w; x++) {
            uint32_t v = m[x];
            if (!v) continue;
            if (!full) v = (v * opa + 128) >> 8;
            d[x] = v >= LV_OPA_MAX ? col : blend565(col, d[x], v);
        }
    }
}

/** An icon in colour (RGB565A8, Yay 0.3.4) at opa, blended straight into the band as blit() blends a mask: its own
 *  colours, its alpha times opa. A snapshot's layer: LVGL draws it. */
static __attribute__((noinline)) void blit_colour(lv_layer_t *layer, const lv_draw_buf_t *b, int x0, int y0, lv_opa_t opa) {
    if (!b || opa <= LV_OPA_MIN) return;
    lv_draw_buf_t *db = layer->draw_buf;
    const int bw = (int)b->header.w, bh = (int)b->header.h;
    if (!db || db->header.cf != LV_COLOR_FORMAT_RGB565) {
        blit_src(layer, b, bw, bh, x0, y0, 0, opa);  // no recolour: an RGB565A8 image is drawn as it is
        return;
    }
    const lv_area_t a = {x0, y0, x0 + bw - 1, y0 + bh - 1};
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const bool full = opa >= LV_OPA_MAX;
    const int w = lv_area_get_width(&in);
    const uint32_t st = b->header.stride, ast = st / 2, dst = db->header.stride;
    const uint8_t *alpha = b->data + st * bh;
    for (int y = in.y1; y <= in.y2; y++) {
        uint16_t *d = (uint16_t *)(db->data + (y - layer->buf_area.y1) * dst) + (in.x1 - layer->buf_area.x1);
        const uint16_t *c = (const uint16_t *)(b->data + (y - y0) * st) + (in.x1 - x0);
        const uint8_t *m = alpha + (y - y0) * ast + (in.x1 - x0);
        for (int x = 0; x < w;) {
            uint32_t v = m[x];
            if (v == 255 && full) {  // a run of opaque pixels: copied whole (B-043), as LV_OPA_MAX or more would be
                int e = x + 1;
                while (e < w && m[e] == 255) e++;
                memcpy(d + x, c + x, (size_t)(e - x) * 2);
                x = e;
                continue;
            }
            if (v) {
                if (!full) v = (v * opa + 128) >> 8;
                d[x] = v >= LV_OPA_MAX ? c[x] : blend565(c[x], d[x], v);
            }
            x++;
        }
    }
}

/** An icon in colour composited onto its disc ahead (yk_more_tile_rgb565, Yay 0.3.4), copied into the band row by row
 *  where the disc as it is drawn now (`size`, disc()) is solid: no blending (固件总策划 12-03: dragging copies). At rest
 *  it is what blit_colour drew there, to the bit; between two sizes (moving), its size class's rest. */
static __attribute__((noinline)) void blit_tile(lv_layer_t *layer, const mask_t *t, int cx, int cy, float size) {
    const lv_draw_buf_t *b = t->buf;
    lv_draw_buf_t *db = layer->draw_buf;
    const int h = disc_half(size);
    const edge_t *q = s.disc[h];
    const int x0 = cx + t->dx, y0 = cy + t->dy, w = (int)b->header.w, bh = (int)b->header.h;
    if (!db || db->header.cf != LV_COLOR_FORMAT_RGB565 || !q) {  // a layer of another kind: LVGL draws it whole
        if (!s_dir.drawing) blit_src(layer, b, w, bh, x0, y0, 0, LV_OPA_COVER);
        return;
    }
    const lv_area_t a = {x0, y0, x0 + w - 1, y0 + bh - 1};
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const uint32_t st = b->header.stride, dst = db->header.stride;
    for (int y = in.y1; y <= in.y2; y++) {
        const int my = y - (cy - h);
        if (my < 0 || my >= 2 * h) continue;
        const int f = q[quarter_at(my, h)].to;
        if (f >= h) continue;
        const int xa = LV_MAX(cx - h + f, in.x1), xb = LV_MIN(cx + h - 1 - f, in.x2);  // the disc's solid middle
        if (xa > xb) continue;
        memcpy((uint16_t *)(db->data + (y - layer->buf_area.y1) * dst) + (xa - layer->buf_area.x1),
               b->data + (y - y0) * st + 2 * (xa - x0), 2 * (xb - xa + 1));
    }
}

/** An icon not made at any size that draws right yet (Yay 0.3.4: those in colour away from the middle are made after the
 *  first frame, 固件总策划 12-03; 0.3.10: in one colour too, a size there was no room for as it is dragged past): drawn
 *  from its 64 x 64 at n x n, the nearest pixel, for the frames until it is. Its colours `src` (RGB565), or NULL and all of
 *  it in `col`; its alpha `alpha`. Never its first character, never in one colour on a page in colour. */
static __attribute__((noinline)) void blit_scaled(lv_layer_t *layer, const uint8_t *src, uint16_t col, const uint8_t *alpha,
                                                  int cx, int cy, int n, lv_opa_t opa) {
    lv_draw_buf_t *db = layer->draw_buf;
    if (!alpha || n < 1 || opa <= LV_OPA_MIN || !db || db->header.cf != LV_COLOR_FORMAT_RGB565) return;
    const int x0 = cx - n / 2, y0 = cy - n / 2;
    const lv_area_t a = {x0, y0, x0 + n - 1, y0 + n - 1};
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const bool full = opa >= LV_OPA_MAX;
    const uint32_t dst = db->header.stride;
    for (int y = in.y1; y <= in.y2; y++) {
        uint16_t *d = (uint16_t *)(db->data + (y - layer->buf_area.y1) * dst) - layer->buf_area.x1;
        const int sy = (y - y0) * 64 / n;
        for (int x = in.x1; x <= in.x2; x++) {
            const int p = sy * 64 + (x - x0) * 64 / n;
            uint32_t v = alpha[p];
            if (!v) continue;
            if (!full) v = (v * opa + 128) >> 8;
            const uint16_t c = src ? (uint16_t)(src[2 * p] | src[2 * p + 1] << 8) : col;
            d[x] = v >= LV_OPA_MAX ? c : blend565(c, d[x], v);
        }
    }
}

/** Pixels x0..x1 of row d (the band's, clipped to [lo, hi]) in col. */
static inline void fill_row(uint16_t *d, int x0, int x1, int lo, int hi, uint16_t col) {
    x0 = LV_MAX(x0, lo), x1 = LV_MIN(x1, hi);
    for (int x = x0; x <= x1; x++) d[x] = col;
}

/** A ring 2h across (edge_mask) centred on (cx, cy) in colour c: blit() of the whole mask, into the display's band. */
static void blit_ring(lv_layer_t *layer, const edge_t *q, int h, int cx, int cy, uint32_t c, lv_opa_t opa) {
    lv_draw_buf_t *db = layer->draw_buf;
    if (!q || opa <= LV_OPA_MIN || !db || db->header.cf != LV_COLOR_FORMAT_RGB565) return;
    const lv_area_t a = {cx - h, cy - h, cx + h - 1, cy + h - 1};
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const uint16_t col = lv_color_to_u16(lv_color_hex(c));
    const bool full = opa >= LV_OPA_MAX;
    for (int y = in.y1; y <= in.y2; y++) {
        uint16_t *d = (uint16_t *)(db->data + (y - layer->buf_area.y1) * db->header.stride) - layer->buf_area.x1;
        const int row = quarter_at(y - a.y1, h);
        const uint8_t *m = edge_ink(q, h, row);
        for (int x = q[row].from; x < q[row].to; x++) {  // and mirrored
            const uint32_t v = full ? m[x] : (m[x] * opa + 128) >> 8;
            const int xl = a.x1 + x, xr = a.x2 - x;
            if (xl >= in.x1 && xl <= in.x2) d[xl] = v >= LV_OPA_MAX ? col : blend565(col, d[xl], v);
            if (xr >= in.x1 && xr <= in.x2) d[xr] = v >= LV_OPA_MAX ? col : blend565(col, d[xr], v);
        }
    }
}

/** A disc onto a layer that is no RGB565 (none of ours is): LVGL's circle. */
static __attribute__((noinline)) void disc_lvgl(lv_layer_t *layer, const lv_area_t *a, uint32_t c, lv_opa_t opa) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    d.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(layer, &d, a);
}

/** A disc centred on (cx, cy). Into the display's band: each row's solid middle filled, its two edges blended from
 *  the mask (a big disc's whole mask from PSRAM cost ~0.5 ms a frame). Only paper is under a disc (they do not
 *  overlap), so a dimmed one's middle is one colour too. */
static void disc(lv_layer_t *layer, int cx, int cy, float diameter, uint32_t c, lv_opa_t opa) {
    const int h = disc_half(diameter);
    const edge_t *q = disc_mask(h);
    if (!q || opa <= LV_OPA_MIN) return;
    lv_draw_buf_t *db = layer->draw_buf;
    const lv_area_t a = {cx - h, cy - h, cx + h - 1, cy + h - 1};
    if (!db || db->header.cf != LV_COLOR_FORMAT_RGB565) return disc_lvgl(layer, &a, c, opa);
    lv_area_t in;
    if (!overlap(&in, &a, &layer->_clip_area) || !overlap(&in, &in, &layer->buf_area)) return;
    const uint16_t col = lv_color_to_u16(lv_color_hex(c));
    const bool full = opa >= LV_OPA_MAX;
    const uint16_t solid = full ? col : blend565(col, lv_color_to_u16(lv_color_hex(YK_PAPER)), opa);
    const uint32_t dst = db->header.stride;
    const int bx = layer->buf_area.x1, lo = in.x1 - bx, hi = in.x2 - bx, left = cx - h - bx;
    for (int y = in.y1; y <= in.y2; y++) {
        uint16_t *d = (uint16_t *)(db->data + (y - layer->buf_area.y1) * dst);
        const int row = quarter_at(y - (cy - h), h), f = q[row].to;
        const uint8_t *m = edge_ink(q, h, row);
        for (int x = q[row].from; x < f; x++) {  // the edges, mirrored
            const uint32_t v = full ? m[x] : (m[x] * opa + 128) >> 8;
            const int xl = left + x, xr = left + 2 * h - 1 - x;
            if (xl >= lo && xl <= hi) d[xl] = blend565(col, d[xl], v);
            if (xr >= lo && xr <= hi) d[xr] = blend565(col, d[xr], v);
        }
        if (f < h) fill_row(d, left + f, left + 2 * h - 1 - f, lo, hi, solid);
    }
}

// ---------------------------------------------------------------- drawing

static bool reaches(const lv_area_t *clip, int cx, int cy, int r) {
    return cx + r >= clip->x1 && cx - r <= clip->x2 && cy + r >= clip->y1 && cy - r <= clip->y2;
}

/** How far an app of radius r draws from its centre: its marks stay inside r (the download mark's edge a pixel past
 *  it); the ring of the one in use reaches 1.13 r. */
static int reach(float r, bool current) { return (int)ceilf(current ? r * 1.15f : r) + 2 + YK_MORE_HALO_W; }

/** An app's size, opacity and light where it is on the screen now: by its distance from the middle (autofocus), so
 *  every frame of a drag changes them; at rest the same as by the honeycomb. */
static float size_at(float x, float y, lv_opa_t *opa, float *lit) {
    const float d = yk_more_from_middle(x, y);
    *opa = yk_more_opa(d);
    if (lit) *lit = yk_more_lit(d);
    return yk_more_size(d);
}

/** How far app i is shaken to the side now. */
static float shake_dx(int i) { return s.shaking && i == s.focus ? yk_more_shake((int)lv_tick_elaps(s.t0)) : 0; }

/** Where each app is this frame, and how big: once, before its first band. */
static void frame_at(void) {
    for (int i = 0; i < s.n; i++) {
        float x, y;
        yk_more_at(yk_more_place(i), s.ox, s.oy, &x, &y);
        s.app[i].size = size_at(x, y, &s.app[i].opa, &s.app[i].lit);
        x += shake_dx(i);
        s.app[i].shown = yk_more_shown(x, y);
        s.app[i].cx = (int16_t)lroundf(x), s.app[i].cy = (int16_t)lroundf(y);
    }
}

/** The app in use's sage ring in a direct frame (B-043): yk_draw_in_use()'s arc (outer radius (38 + 2) k, width
 *  YK_APPS_RING_W k: round r + 2 k), as an A8 mask by its outer radius, made when first drawn, its centre on a pixel
 *  corner as the discs'. */
static __attribute__((noinline)) void ring_in_use(lv_layer_t *layer, int cx, int cy, float r, float k, lv_opa_t opa) {
    int ro = (int)lroundf(r + 2 * k);
    if (ro < 2) ro = 2;
    if (ro >= DISC_N) ro = DISC_N - 1;
    if (!s_dir.ring[ro]) s_dir.ring[ro] = edge_mask(ro, LV_MAX(1, lroundf(YK_APPS_RING_W * k)));
    blit_ring(layer, s_dir.ring[ro], ro, cx, cy, YK_SAGE, opa);
}

static void draw_app(lv_layer_t *layer, int i) {
    const app_t *a = &s.app[i];
    lv_opa_t opa = s.app[i].opa;
    const float size = s.app[i].size, r = size / 2, k = r / YK_MARK_DISC_R;
    const int cx = s.app[i].cx, cy = s.app[i].cy;
    if (!reaches(&layer->_clip_area, cx, cy, reach(r, a->current))) return;
    const bool middle = i == s.focus;
    const bool cloud = a->where == YK_MORE_CLOUD && !a->current;
    const bool dim = cloud && !middle;  // the middle one as it is (the design's)
    const bool soon = a->where == YK_MORE_SOON;
    if (soon) opa = (lv_opa_t)(opa * YK_MORE_CLOUD_OPA / 255);  // all of it at 42 %, in the middle too
    // Autofocus: the one near the middle lit, a soft ink halo round it and its disc a shade lighter, more the nearer.
    const int64_t t_disc = esp_timer_get_time();
    const bool lit = a->lit > YK_MORE_LIT_MIN;
    if (lit) disc(layer, cx, cy, size + 2 * YK_MORE_HALO_W, YK_INK, (lv_opa_t)(opa * a->lit * s_halo_opa / 255));
    disc(layer, cx, cy, size, lit ? yk_rim_mix(PANEL_LIT, YK_PANEL, (lv_opa_t)(255 * a->lit)) : YK_PANEL, opa);
    const int64_t t_icon = esp_timer_get_time();
    s_disc_us += (int)(t_icon - t_disc);
    const uint32_t ink = dim ? yk_rim_mix(YK_INK, YK_PANEL, YK_MORE_CLOUD_OPA) : YK_INK;
    // Its size's mask, or the nearest one made (a size between two not made yet: made while nothing moves).
    int g = yk_more_size_class(size);
    if (!face_mask(i, g, false)) {
        s.prep = true;
        if (s.timer) lv_timer_resume(s.timer);
    }
    const bool colour = s.colour && a->color;  // Yay 0.3.4
    const mask_t *ic = NULL;
    if (mono_icon(a) || colour) {
        // An icon only where it draws right (yk_more_pick_size, BOSS-2 12-03 on #3486): one composited onto another
        // size's disc not onto a disc of another shade or the lit one (a square round it), one drawn over the disc
        // not two sizes off. None: scaled from its 64 x 64, below.
        unsigned made = 0, tile = 0;
        for (int c = 0; c < GLYPHS; c++) {
            const mask_t *t = face_mask(i, c, false);
            if (t) made |= 1u << c, tile |= t->tile ? 1u << c : 0;
        }
        const int p = yk_more_pick_size(g, a->lit, made, tile);
        if (p >= 0) ic = face_mask(i, g = p, false);
    } else if (!face_mask(i, g, false)) {  // its first character: the nearest size made, as before
        for (int step = 1; step < GLYPHS; step++) {
            if (g - step >= 0 && face_mask(i, g - step, false)) { g -= step; break; }
            if (g + step < GLYPHS && face_mask(i, g + step, false)) { g += step; break; }
        }
    }
    const mask_t *m = ic ? NULL : glyph_mask(i, g, false);
    const lv_font_t *f = s.glyph_font[g];
    const lv_opa_t icon_opa = dim ? (lv_opa_t)(opa * YK_MORE_CLOUD_OPA / 255) : opa;
    if (ic && ic->tile) {  // composited ahead onto its disc (the far sizes, in colour or in one): copied
        blit_tile(layer, ic, cx, cy, size);
    } else if (ic && colour) {  // as it is, dimmed over its disc as the first character is
        blit_colour(layer, ic->buf, cx + ic->dx, cy + ic->dy, icon_opa);
    } else if (colour) {  // none made yet at any size (after the first frame): from its 64 x 64 meanwhile
        blit_scaled(layer, a->color, 0, a->color + 2 * 64 * 64, cx, cy, yk_more_icon_px(g), icon_opa);
        s.prep = true;
        if (s.timer) lv_timer_resume(s.timer);
    } else if (ic) {  // in its colour, dimmed as the first character is
        const uint32_t c = dim ? yk_rim_mix(a->icon_color, YK_PANEL, YK_MORE_CLOUD_OPA) : a->icon_color;
        blit(layer, ic->buf, cx + ic->dx, cy + ic->dy, c, opa);
    } else if (mono_icon(a)) {  // this size not made yet, or no room for it as it is dragged past (0.3.10)
        const uint32_t c = dim ? yk_rim_mix(a->icon_color, YK_PANEL, YK_MORE_CLOUD_OPA) : a->icon_color;
        blit_scaled(layer, NULL, lv_color_to_u16(lv_color_hex(c)), a->icon, cx, cy, yk_more_icon_px(g), opa);
        s.prep = true;
        if (s.timer) lv_timer_resume(s.timer);
    } else if (m) {
        blit(layer, m->buf, cx + m->dx, cy - lv_font_get_line_height(f) / 2 + m->dy, ink, opa);
    } else if (f && a->first[0] && s_dir.drawing) {  // not made yet, a direct frame: nothing this frame
        s.prep = true;
    } else if (f && a->first[0]) {  // not made yet: as text, once (the timer makes it)
        const int h = lv_font_get_line_height(f);
        const lv_area_t box = {cx - (int)r, cy - h / 2, cx + (int)r - 1, cy - h / 2 + h - 1};
        yk_draw_text(layer, a->first, f, ink, opa, &box);
        s.prep = true;
        if (s.timer) lv_timer_resume(s.timer);
    }
    s_icon_us += (int)(esp_timer_get_time() - t_icon);
    if (a->current && s_dir.drawing) ring_in_use(layer, cx, cy, r, k, opa);  // B-043: LVGL's arc, as a mask
    else if (a->current) yk_draw_in_use(layer, cx, cy, YK_MARK_DISC_R, k, opa);
    if (size <= 50 || soon) return;  // the marks only on the bigger ones (the design's); none on one coming soon
    if (a->update && a->where == YK_MORE_SLOT) {
        // a newer version (0.1.12): a coral dot in a paper ring, upper right (as on the ring)
        int dx, dy;
        float dr, edge;
        yk_apps_update_dot(cx, cy, k, &dx, &dy, &dr, &edge);
        disc(layer, dx, dy, 2 * edge, YK_PAPER, opa);
        disc(layer, dx, dy, 2 * dr, YK_CORAL, opa);
    }
    if (a->where == YK_MORE_CACHE && !a->current) {
        // a hollow sage ring: sage, and paper inside
        const int mx = cx + (int)lroundf(YK_APPS_CACHE_D * k), my = cy + (int)lroundf(YK_APPS_CACHE_D * k);
        disc(layer, mx, my, 2 * YK_APPS_CACHE_R * k, YK_SAGE, opa);
        disc(layer, mx, my, 2 * (YK_APPS_CACHE_R - YK_APPS_CACHE_W) * k, YK_PAPER, opa);
    } else if (cloud) {
        // a sage dot with a paper arrow pointing down
        const int bx = cx + (int)lroundf(YK_APPS_BADGE_D * k), by = cy + (int)lroundf(YK_APPS_BADGE_D * k);
        disc(layer, bx, by, 2 * YK_APPS_BADGE_R * k, YK_SAGE, opa);
        const lv_draw_buf_t *b = k >= 0.5f ? arrow_mask((int)lroundf(r)) : NULL;
        if (b) blit(layer, b, bx - (int)b->header.w / 2, by - (int)b->header.h / 2, YK_PAPER, opa);
    }
}

/** The page over its paper in this layer's area: the apps, then the two lines. Inlined into its two callers: the
 *  drawing's deepest path (draw_cb's) as deep as before. */
static inline __attribute__((always_inline)) void draw_page(lv_layer_t *layer) {
    const int64_t t0 = esp_timer_get_time();
    s_bands++;
    s_px += lv_area_get_size(&layer->_clip_area);
    int shown = 0;
    for (int i = 0; i < s.n; i++) {
        if (!s.app[i].shown) continue;
        shown++;
        draw_app(layer, i);
    }
    if (shown > s_stats.shown_max) s_stats.shown_max = shown;
    // Grey for what is not on the device yet (to download, coming soon), sage for what is
    const bool cloud = s.n && (s.app[s.focus].where == YK_MORE_CLOUD || s.app[s.focus].where == YK_MORE_SOON) &&
                       !s.app[s.focus].current;
    static const int Y[2] = {YK_MORE_NAME_Y, YK_MORE_STATE_Y};
    const uint32_t color[2] = {YK_INK, cloud ? YK_INK2 : YK_SAGE_TEXT};
    for (int i = 0; i < 2; i++)
        if (s.line[i].buf && s.line_opa[i])
            blit(layer, s.line[i].buf, YK_CX + s.line[i].dx, Y[i] + s.line[i].dy, color[i], s.line_opa[i]);
    s_draw_us += (int)(esp_timer_get_time() - t0);
}

static void draw_cb(lv_event_t *e) {
    lv_layer_t *layer = lv_event_get_layer(e);
    const int64_t t0 = esp_timer_get_time();
    if (s_obj_t0) s_bg_us += (int)(t0 - s_obj_t0), s_obj_t0 = 0;  // LVGL filled the band's paper meanwhile
    draw_page(layer);
}

static void direct_begin(void);

/** Area a of the page to draw again: LVGL's invalidation, or a direct frame's (B-043). */
static void changed(const lv_area_t *a) {
    if (!s_dir.on) {
        lv_obj_invalidate_area(s.root, a);
    } else if (s_dir.n < DIRECT_RECTS) {
        s_dir.rect[s_dir.n++] = *a;
    } else {
        s_dir.all = true;
    }
}

/** The band the apps are drawn in, in strips the display's height, each as wide as the glass is there. */
static void invalidate_strips(void) {
    for (int y = BAND_TOP; y <= BAND_BOTTOM; y += STRIP) {
        const int y2 = LV_MIN(y + STRIP - 1, BAND_BOTTOM);
        const int near = y <= YK_CY && y2 >= YK_CY ? 0 : LV_MIN(abs(y - YK_CY), abs(y2 - YK_CY));
        const int half = near >= YK_CX ? 0 : (int)ceilf(sqrtf((float)(YK_CX * YK_CX - near * near)));
        const lv_area_t a = {YK_CX - half, y, YK_CX + half - 1, y2};
        changed(&a);
    }
}

/** App i's box as it would be drawn now; false when it is not shown. */
static bool app_box(int i, lv_area_t *out) {
    float x, y;
    yk_more_at(yk_more_place(i), s.ox, s.oy, &x, &y);
    if (!yk_more_shown(x, y)) return false;
    lv_opa_t opa;
    const float size = size_at(x, y, &opa, NULL);
    x += shake_dx(i);
    const int cx = (int)lroundf(x), cy = (int)lroundf(y), h = reach(size / 2, s.app[i].current);
    *out = (lv_area_t){cx - h, cy - h, cx + h, cy + h};
    return true;
}

/** Everything a move or a drag changed since the last frame: each app's box where it was drawn and where it is now
 *  (one area: an app moves a few pixels a frame); all of it in strips when too many apps are shown for LVGL's areas. */
static void invalidate_band(void) {
    direct_begin();
    int shown = 0;
    for (int i = 0; i < s.n; i++) {
        app_t *p = &s.app[i];
        p->is = app_box(i, &p->next);
        shown += p->is || p->boxed;
    }
    for (int i = 0; i < s.n; i++) {
        app_t *p = &s.app[i];
        if (shown <= BOXES_MAX && (p->is || p->boxed)) {
            lv_area_t a = p->is ? p->next : p->box;
            if (p->is && p->boxed) {
                a.x1 = LV_MIN(a.x1, s.app[i].box.x1), a.y1 = LV_MIN(a.y1, s.app[i].box.y1);
                a.x2 = LV_MAX(a.x2, s.app[i].box.x2), a.y2 = LV_MAX(a.y2, s.app[i].box.y2);
            }
            changed(&a);
        }
        p->boxed = p->is;
        if (p->is) p->box = p->next;
    }
    if (shown > BOXES_MAX) invalidate_strips();
}

/** Where the two lines are drawn now: redrawn there. */
static void invalidate_lines(void) {
    static const int Y[2] = {YK_MORE_NAME_Y, YK_MORE_STATE_Y};
    for (int i = 0; i < 2; i++) {
        const mask_t *m = &s.line[i];
        if (!m->buf) continue;
        const lv_area_t a = {YK_CX + m->dx, Y[i] + m->dy, YK_CX + m->dx + (int)m->buf->header.w - 1,
                             Y[i] + m->dy + (int)m->buf->header.h - 1};
        changed(&a);
    }
}

// ---------------------------------------------------------------- B-043: frames straight to the panel

static void frame_done(int64_t now);
static int shown_from(lv_obj_t *o, int from);

/** Nothing of LVGL's over the page (after it on its screen, on the top or the system layer): only then may the page
 *  send its own frames, LVGL's not shown meanwhile. */
static bool nothing_over(void) {
    lv_obj_t *parent = lv_obj_get_parent(s.root);
    return !shown_from(parent, (int)lv_obj_get_index(s.root) + 1) && !shown_from(lv_layer_top(), 0) &&
           !shown_from(lv_layer_sys(), 0);
}

/** As the honeycomb starts to move (invalidate_band): the page sends its frames itself from now on, unless turned off,
 *  before its first frame, or with something over it. The first sends all of the page's band and lines. */
static void direct_begin(void) {
    if (s_dir.on || s_dir.off || !s.root || !s.first_frame || !(s.moving || s.dragging || s.shaking)) return;
    if (!nothing_over()) return;  // LVGL's to show over it: through LVGL, as before
    const esp_err_t err = board_direct_begin();
    if (err != ESP_OK) {  // through LVGL, as before
        s_dir.fails++;
        ESP_LOGW(TAG, "direct: begin %s, through LVGL", esp_err_to_name(err));
        return;
    }
    s_dir.on = s_dir.all = true;
    s_dir.n = 0;
    s_dir.still_at = 0;
    s_dir.begins++;
}

/** LVGL draws and sends again: the whole screen once (board_direct_end), the same pixels. */
static void direct_end(void) {
    if (!s_dir.on) return;
    s_dir.on = s_dir.all = false;
    s_dir.n = 0;
    s_dir.ends++;
    board_direct_end();
}

/** The changed areas' left and right edges in rows y0..y1, even-aligned and on the screen; false: none there. */
static bool span(int y0, int y1, int *x0, int *x1) {
    int a = BOARD_LCD_H_RES, b = -1;
    for (int i = 0; i < s_dir.n; i++) {
        const lv_area_t *r = &s_dir.rect[i];
        if (r->y2 < y0 || r->y1 > y1) continue;
        a = LV_MIN(a, r->x1), b = LV_MAX(b, r->x2);
    }
    a = LV_MAX(a, 0) & ~1, b = LV_MIN(b, BOARD_LCD_H_RES - 1) | 1;
    if (b >= BOARD_LCD_H_RES) b = BOARD_LCD_H_RES - 1;
    *x0 = a, *x1 = b;
    return a <= b;
}

/** The pieces to send: from the top of what changed down, each as many rows as a half holds at its width. */
static int direct_chunks(size_t bytes) {
    int top = BOARD_LCD_V_RES, bottom = -1, k = 0;
    for (int i = 0; i < s_dir.n; i++) top = LV_MIN(top, s_dir.rect[i].y1), bottom = LV_MAX(bottom, s_dir.rect[i].y2);
    top = LV_MAX(top, 0) & ~1, bottom = LV_MIN(bottom, BOARD_LCD_V_RES - 1);
    const int least = (int)(bytes / (BOARD_LCD_H_RES * 2)) & ~1;  // rows of a whole width
    for (int y = top; y <= bottom && k < DIRECT_CHUNKS;) {
        int h = LV_MIN(least, (bottom - y + 2) & ~1), x0, x1;
        if (y + h > BOARD_LCD_V_RES) h = BOARD_LCD_V_RES - y;
        if (!span(y, y + h - 1, &x0, &x1)) {
            y += h;
            continue;
        }
        // Narrower: more rows a half, as long as the wider span they bring still fits.
        const int more = LV_MIN((int)(bytes / ((size_t)(x1 - x0 + 1) * 2)) & ~1, (bottom - y + 2) & ~1);
        int m0, m1;
        if (more > h && y + more <= BOARD_LCD_V_RES && span(y, y + more - 1, &m0, &m1) &&
            (size_t)(m1 - m0 + 1) * more * 2 <= bytes)
            h = more, x0 = m0, x1 = m1;
        s_dir.chunk[k++] = (chunk_t){(int16_t)x0, (int16_t)y, (int16_t)(x1 - x0 + 1), (int16_t)h};
        y += h;
    }
    return k;
}

/** Pixels px of p (RGB565) in the panel's byte order. */
static void to_panel(uint8_t *p, int px) {
    uint32_t *w = (uint32_t *)p;
    for (int i = 0; i < px / 2; i++) w[i] = ((w[i] & 0xff00ff00u) >> 8) | ((w[i] & 0x00ff00ffu) << 8);
}

/** A frame of what changed (changed()), drawn into the band's halves one piece at a time and sent while the next is
 *  drawn; done once the panel has the last. From the timer and the finger's events, in LVGL's task, lock held. */
static __attribute__((noinline)) void direct_frame(void) {
    if (!s_dir.on || (!s_dir.n && !s_dir.all)) return;
    const int64_t t0 = esp_timer_get_time();
    if (s_ready_us && (s.moving || s.dragging)) {  // as on_refr: since the last frame was done
        const int gap = (int)((t0 - s_ready_us) / 1000);
        if (gap > s_stats.gap_max_ms) s_stats.gap_max_ms = gap;
    }
    s.refr_us = t0;
    s_bands = s_px = s_draw_us = 0;
    s_render_us = s_disc_us = s_icon_us = s_wait_us = s_flush_us = 0;
    s_pre_us = s_bg_us = s_post_us = 0;
    board_lcd_timing_get(&s_bitmap_t0, NULL);
    frame_at();
    s_layout_us = (int)(esp_timer_get_time() - t0);
    if (s_dir.all) {  // the first: all of the page that moves, and its lines
        s_dir.all = false;
        s_dir.n = 0;
        for (int y = BAND_TOP; y <= BAND_BOTTOM; y += STRIP) {
            const int y2 = LV_MIN(y + STRIP - 1, BAND_BOTTOM);
            const int near = y <= YK_CY && y2 >= YK_CY ? 0 : LV_MIN(abs(y - YK_CY), abs(y2 - YK_CY));
            const int half = near >= YK_CX ? 0 : (int)ceilf(sqrtf((float)(YK_CX * YK_CX - near * near)));
            changed(&(lv_area_t){YK_CX - half, y, YK_CX + half - 1, y2});
        }
        changed(&(lv_area_t){YK_CX - YK_MORE_LINE_W / 2 - 2, YK_MORE_NAME_Y - 4, YK_CX + YK_MORE_LINE_W / 2 + 2,
                             YK_MORE_STATE_Y + 36});  // a line's height below each line's top (24 and 22 px)
    }
    uint8_t *half[2];
    size_t bytes;
    const esp_err_t got = board_direct_halves(half, &bytes);
    if (got != ESP_OK) {
        s_dir.fails++;
        ESP_LOGW(TAG, "direct: band %s, LVGL draws again", esp_err_to_name(got));
        direct_end();
        return;
    }
    const int n = direct_chunks(bytes);
    s_dir.n = 0;
    const uint16_t paper = lv_color_to_u16(lv_color_hex(YK_PAPER));
    const uint32_t paper2 = (uint32_t)paper << 16 | paper;
    esp_err_t err = ESP_OK;
    s_dir.drawing = true;
    for (int i = 0; i < n && err == ESP_OK; i++) {
        const chunk_t *c = &s_dir.chunk[i];
        uint8_t *p = half[i & 1];
        const int px = c->w * c->h;
        uint32_t *w = (uint32_t *)p;
        for (int j = 0; j < px / 2; j++) w[j] = paper2;
        lv_draw_buf_init(&s_dir.buf, c->w, c->h, LV_COLOR_FORMAT_RGB565, c->w * 2, p, bytes);
        memset(&s_dir.layer, 0, sizeof(s_dir.layer));
        s_dir.layer.draw_buf = &s_dir.buf;
        s_dir.layer.color_format = LV_COLOR_FORMAT_RGB565;
        s_dir.layer.buf_area = (lv_area_t){c->x, c->y, c->x + c->w - 1, c->y + c->h - 1};
        s_dir.layer._clip_area = s_dir.layer.buf_area;
        s_px += px;
        draw_page(&s_dir.layer);
        to_panel(p, px);
        const int64_t ts = esp_timer_get_time();
        err = board_direct_send(i & 1, c->x, c->y, c->w, c->h, i == n - 1);
        s_flush_us += (int)(esp_timer_get_time() - ts);
    }
    s_dir.drawing = false;
    if (err != ESP_OK) {
        s_dir.fails++;
        ESP_LOGW(TAG, "direct: send %s, LVGL draws again", esp_err_to_name(err));
        direct_end();
        return;
    }
    s_dir.frames++;
    const int64_t now = esp_timer_get_time();
    s_render_us = (int)(now - t0);
    frame_done(now);
}

/** After the timer's or a finger's work: a direct frame of what it changed, or, still long enough, LVGL again. */
static void direct_after(bool still) {
    if (!s_dir.on) return;
    if (!nothing_over()) {  // something of LVGL's came over the page (a notice, a line, another page): LVGL draws it all
        ESP_LOGI(TAG, "direct: something over the page, LVGL draws again");
        direct_end();
        return;
    }
    direct_frame();
    if (!still) {
        s_dir.still_at = 0;
    } else if (!s_dir.still_at) {
        s_dir.still_at = lv_tick_get() | 1;
    } else if (lv_tick_elaps(s_dir.still_at) >= DIRECT_LINGER_MS) {
        direct_end();
    }
}

/** The two lines above the honeycomb (0.1.18: up there a thumb sliding from below never covers them): the middle
 *  one's name and where it is, made into masks here (not while drawing). A new name fades in (yk_more_fade). */
static void set_lines(void) {
    const bool en = yk_ui_is_english();
    const app_t *a = s.n ? &s.app[s.focus] : NULL;
    const char *name = a ? a->name : yk_word_in(en, YK_STR_YAYKIT_MORE_NO_APPS);
    char line[64] = "";
    if (a && a->recommended && !a->current)
        yk_more_recommended_line(a->eta_s, en, line, sizeof(line));
    else if (a)
        yk_more_state_line(a->where, a->current, a->preview, a->bytes, a->eta_s, en, line, sizeof(line));
    char fit_name[sizeof(s.name)], fit_state[sizeof(s.state)];
    if (s.name_font) {
        const int room = yk_more_line_room(YK_MORE_NAME_Y, lv_font_get_line_height(s.name_font));
        yk_text_fit(name, glyph_w, (void *)s.name_font, room, fit_name, sizeof(fit_name));
    } else {
        snprintf(fit_name, sizeof(fit_name), "%s", name);
    }
    if (s.state_font) {
        const int room = yk_more_line_room(YK_MORE_STATE_Y, lv_font_get_line_height(s.state_font));
        yk_text_fit(line, glyph_w, (void *)s.state_font, room, fit_state, sizeof(fit_state));
    } else {
        snprintf(fit_state, sizeof(fit_state), "%s", line);
    }
    const bool new_name = strcmp(fit_name, s.name) || !s.line[0].buf;
    if (!new_name && !strcmp(fit_state, s.state) && s.line[1].buf) return;
    invalidate_lines();  // where the words were
    snprintf(s.name, sizeof(s.name), "%s", fit_name);
    snprintf(s.state, sizeof(s.state), "%s", fit_state);
    text_mask(s.name, s.name_font, YK_MORE_LINE_W, &s.line[0]);
    text_mask(s.state, s.state_font, YK_MORE_LINE_W, &s.line[1]);
    if (new_name) {  // in from nothing, on the timer
        s.line_opa[0] = s.line_opa[1] = 0;
        s.fade_at = lv_tick_get();
        if (s.timer) lv_timer_resume(s.timer);
    }
    invalidate_lines();  // and where they are
}

/** The lines' opacities a tick on: towards full, or towards the drag's (55 %, 40 %) while a finger drags. True while
 *  they are still on their way. */
static bool fade_lines(void) {
    const bool dragging = s.dragging || s.dev_drag;
    const uint8_t want[2] = {dragging ? YK_MORE_DRAG_NAME_OPA : 255, dragging ? YK_MORE_DRAG_STATE_OPA : 255};
    const uint32_t now = lv_tick_get();
    const int dt = (int)(now - s.fade_at);
    s.fade_at = now;
    bool moved = false;
    for (int i = 0; i < 2; i++) {
        const uint8_t v = yk_more_fade(s.line_opa[i], want[i], dt);
        moved |= v != s.line_opa[i];
        s.line_opa[i] = v;
    }
    if (moved) invalidate_lines();
    return s.line_opa[0] != want[0] || s.line_opa[1] != want[1];
}

/** Another app is in the middle now: the caller's tick (Yay's 「嗒」, the settings dial's). */
static void focus_changed(void) {
    if (s_focus_cb) s_focus_cb(s.focus, s_focus_ctx);
}

// ---------------------------------------------------------------- motion and touches

/** Moves app i to the middle (from wherever the honeycomb is), its sizes coming with it. */
static void move_to(int i) {
    s.shaking = false;
    s.from = s.focus;
    s.focus = i;
    if (s.from != i) focus_changed();
    s.k = s.from == i ? 1 : 0;
    s.ax = s.ox, s.ay = s.oy;
    yk_more_offset_for(i, &s.bx, &s.by);
    s.t0 = lv_tick_get();
    s.moving = true;
    // The first characters the move shows (each app's sizes from the last middle one's to the new one's), before its
    // first frame: drawn as text, one would cost a frame twice the time. The idle ticks have made most of them.
    for (int j = 0; j < s.n; j++) {
        float x0, y0, x1, y1;
        yk_more_at(yk_more_place(j), s.ax, s.ay, &x0, &y0);
        yk_more_at(yk_more_place(j), s.bx, s.by, &x1, &y1);
        if (!yk_more_shown(x0, y0) && !yk_more_shown(x1, y1)) continue;
        const int g0 = yk_more_size_class(yk_more_size(yk_more_apart(j, s.from)));
        const int g1 = yk_more_size_class(yk_more_size(yk_more_apart(j, i)));
        for (int g = LV_MIN(g0, g1); g <= LV_MAX(g0, g1); g++) face_mask(j, g, true);
    }
    s.prep = true;
    lv_timer_resume(s.timer);
    set_lines();
}

/** Autofocus: the nearest to the middle is the focus while the honeycomb moves; its name and where it is follow. */
static void follow_focus(void) {
    const int f = yk_more_nearest(s.n, s.ox, s.oy);
    if (f == s.focus) return;
    s.focus = s.from = f;
    s.k = 1;
    set_lines();
    focus_changed();
}

static void tick_body(lv_timer_t *t) {
    const bool fading = fade_lines();
    if (s.shaking) {
        if (lv_tick_elaps(s.t0) >= YK_MORE_SHAKE_MS) s.shaking = false;  // its last frame: back in place
        invalidate_band();
        return;
    }
    if (s.dev_drag) {
        const int ms = (int)lv_tick_elaps(s.t0);
        const float f = ms >= DEV_DRAG_MS ? 1 : (float)ms / DEV_DRAG_MS;
        float ox = s.press_ox + s.dev_dx * f, oy = s.press_oy + s.dev_dy * f;
        yk_more_clamp(s.n, &ox, &oy);
        s.ox = ox, s.oy = oy;
        follow_focus();
        invalidate_band();
        if (f >= 1) {  // let go
            s.dev_drag = s.dragging = false;
            move_to(yk_more_nearest(s.n, s.ox, s.oy));
        }
        return;
    }
    if (!s.moving) {
        // Nothing made before the first frame (12-03: one in colour, ~20 ms, was made ahead of it); a second at most,
        // were the display not refreshed.
        if (!s.pressed && s.prep && (s.first_frame || esp_timer_get_time() - s.opened_us > 1000000)) {
            const int64_t t = esp_timer_get_time();
            s.prep = prep_step();
            const int ms = (int)((esp_timer_get_time() - t) / 1000);
            if (ms > s_stats.prep_max_ms) s_stats.prep_max_ms = ms;
        }
        if (!s.prep && !fading) lv_timer_pause(t);
        return;
    }
    const int ms = (int)lv_tick_elaps(s.t0);
    const bool done = yk_more_move(s.ax, s.ay, s.bx, s.by, ms, &s.ox, &s.oy);
    if (s.from != s.focus) s.k = yk_more_ease(ms);
    invalidate_band();
    if (done) s.moving = false, s.k = 1, s.from = s.focus;
}

static void tick(lv_timer_t *t) {
    tick_body(t);
    if (!s_dir.on) return;
    direct_after(!s.moving && !s.dragging && !s.dev_drag && !s.shaking && !s.pressed);
    if (s_dir.on) lv_timer_resume(t);  // on until LVGL draws again
}

static void on_press(lv_event_t *e) {
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_indev_get_point(in, &s.press_at);
    s.pressed = true;
    s.dragging = s.dragged = false;
    if (s.shaking) {  // back in place under the finger
        s.shaking = false;
        invalidate_band();
    }
    if (s.moving) {  // a finger takes it where it is, with the sizes it was going to
        s.moving = false;
        s.k = 1, s.from = s.focus;
        invalidate_band();
    }
    s.press_ox = s.ox, s.press_oy = s.oy;
    // What it went down on, where the honeycomb is now (a motion under way stopped above).
    yk_tap_press(&s.tap, yk_more_hit(s.n, s.focus, s.ox, s.oy, s.press_at.x, s.press_at.y), s.press_at.x, s.press_at.y,
                 lv_tick_get());
}

static void on_pressing(lv_event_t *e) {
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in || !s.pressed) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    yk_tap_move(&s.tap, p.x, p.y);
    const int dx = p.x - s.press_at.x, dy = p.y - s.press_at.y;
    // A drag from LVGL's own threshold on (as a scroll starts): a tap below it.
    if (!s.dragging && abs(dx) <= LV_INDEV_DEF_SCROLL_LIMIT && abs(dy) <= LV_INDEV_DEF_SCROLL_LIMIT) return;
    if (!s.dragging) {  // the lines dim while it drags (the timer fades them)
        s.fade_at = lv_tick_get();
        lv_timer_resume(s.timer);
    }
    s.dragging = true;
    float ox = s.press_ox + (float)dx, oy = s.press_oy + (float)dy;
    yk_more_clamp(s.n, &ox, &oy);
    if (ox == s.ox && oy == s.oy) return;
    s.ox = ox, s.oy = oy;
    follow_focus();
    invalidate_band();
    direct_after(false);
}

static void on_release(lv_event_t *e) {
    (void)e;
    s.pressed = false;
    s.dragged = s.dragging;
    // The nearest to the middle comes there (the same one: back into place, the honeycomb's bounce); no flinging on.
    if (s.dragging) move_to(yk_more_nearest(s.n, s.ox, s.oy));
    s.dragging = false;
}

static void tapped(int i) {
    if (i < 0) return;
    // Not the middle one: on the device, opened at once; to download or coming soon, to the middle first so that its
    // line below (约 40 秒, 即将推出) is seen (the delivery 2.6 C).
    if (i != s.focus && !yk_more_opens_at_once(s.app[i].where)) {
        move_to(i);
        return;
    }
    if (s.app[i].where == YK_MORE_SOON) {  // not out yet: it only shakes a little (no install, no page)
        if (!s.moving) {
            s.shaking = true;
            s.t0 = lv_tick_get();
            lv_timer_resume(s.timer);
        }
        return;
    }
    if (s.cb) s.cb(i, s.ctx);
}

/** The finger let go: a tap (yk_tap: down and up on the same app, still, not held) on that app, else nothing. */
static void on_click(lv_event_t *e) {
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int hit = yk_more_hit(s.n, s.focus, s.ox, s.oy, p.x, p.y);
    const bool tap = yk_tap_release(&s.tap, hit, p.x, p.y, lv_tick_get());
    char line[64];
    puts(yk_tap_line(&s.tap, "more", line, sizeof(line)));
    if (!tap || s.dragged) return;
    tapped(hit);
}

/** The frames while it moves (yay perf has the rest): render and send, between the display's two events. */
static __attribute__((noinline)) void frame_sums(int ms);
static void frame_done(int64_t now);

static void on_refr(lv_event_t *e) {
    if (!s.root || s_dir.on) return;  // B-043: the page's frames are its own then (LVGL draws only what else changed)
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) {
        s.refr_us = esp_timer_get_time();
        s_bands = s_px = s_draw_us = 0;
        s_render_us = s_disc_us = s_icon_us = s_wait_us = s_flush_us = 0;
        s_pre_us = s_bg_us = s_post_us = 0;
        s_band_t0 = s_obj_t0 = s_post_t0 = 0;
        board_lcd_timing_get(&s_bitmap_t0, NULL);
        if (s_ready_us && (s.moving || s.dragging)) {  // since the last frame was done: the lock held elsewhere, a tick
            const int gap = (int)((s.refr_us - s_ready_us) / 1000);
            if (gap > s_stats.gap_max_ms) s_stats.gap_max_ms = gap;
        }
        frame_at();
        s_layout_us = (int)(esp_timer_get_time() - s.refr_us);
        return;
    }
    const int64_t now = esp_timer_get_time();
    if (!s.first_frame) {
        s_ready_us = s.moving || s.dragging ? now : 0;
        s.first_frame = true;
        s_stats.first_frame_ms = (int)((now - s.opened_us) / 1000);
        return;
    }
    frame_done(now);
}

/** A frame done at `now` (LVGL's, or a direct one, B-043): a moving one's time into the sums, since s.refr_us. */
static void frame_done(int64_t now) {
    s_ready_us = s.moving || s.dragging ? now : 0;  // a gap only between two frames of a move or a drag (12-03)
    if (!s.refr_us || (!s.moving && !s.dragging)) return;
    const int ms = (int)((now - s.refr_us) / 1000);
    s_stats.frames++;
    s_hist[ms < YK_MORE_HIST_MS ? ms : YK_MORE_HIST_MS - 1]++;
    if (ms > YK_MORE_SLOW_MS && s_slow_n++ < YK_MORE_SLOW_MAX)
        s_slow[s_slow_n - 1] = (yk_more_slow_t){.ms = (uint16_t)ms, .at_ms = (uint32_t)(now / 1000)};
    s_frame_sum_us += now - s.refr_us;
    if (ms > s_stats.frame_max_ms) s_stats.frame_max_ms = ms;
    int *part = s.dragging ? &s_stats.drag_max_ms : &s_stats.move_max_ms;
    if (ms > *part) *part = ms;
    s_stats.frame_avg_ms = (int)(s_frame_sum_us / s_stats.frames / 1000);
    s_bands_sum += s_bands, s_px_sum += s_px, s_draw_sum += s_draw_us;
    s_stats.bands = (int)(s_bands_sum / s_stats.frames);
    s_stats.kpx = (int)(s_px_sum / s_stats.frames / 1000);
    s_stats.draw_ms = (int)(s_draw_sum / s_stats.frames / 1000);
    s_layout_sum += s_layout_us, s_render_sum += s_render_us, s_disc_sum += s_disc_us, s_icon_sum += s_icon_us;
    s_wait_sum += s_wait_us, s_flush_sum += s_flush_us;
    s_stats.layout_us = (int)(s_layout_sum / s_stats.frames);
    s_stats.render_us = (int)(s_render_sum / s_stats.frames);
    s_stats.disc_us = (int)(s_disc_sum / s_stats.frames);
    s_stats.icon_us = (int)(s_icon_sum / s_stats.frames);
    s_stats.flush_wait_us = (int)(s_wait_sum / s_stats.frames);
    s_stats.flush_us = (int)(s_flush_sum / s_stats.frames);
    frame_sums(ms);
}

/** B-043: this moving frame into yk_more_frame_stats_t (after s_stats' sums), and the slowest one's own. */
static __attribute__((noinline)) void frame_sums(int ms) {
    yk_more_frame_stats_t *f = &s_fstats;
    const int n = s_stats.frames;
    int64_t bitmap;
    board_lcd_timing_get(&bitmap, NULL);
    s_bitmap_us = bitmap >= s_bitmap_t0 ? (int)(bitmap - s_bitmap_t0) : 0;  // 0 unless board_lcd_timing() is on
    s_pre_sum += s_pre_us, s_bg_sum += s_bg_us, s_post_sum += s_post_us, s_bitmap_sum += s_bitmap_us;
    f->frames = n;
    f->render_us = s_stats.render_us, f->wait_us = s_stats.flush_wait_us, f->flush_us = s_stats.flush_us;
    f->draw_us = (int)(s_draw_sum / n);
    f->pre_us = (int)(s_pre_sum / n), f->bg_us = (int)(s_bg_sum / n), f->post_us = (int)(s_post_sum / n);
    f->bitmap_us = (int)(s_bitmap_sum / n);
    if (ms < f->max_ms) return;
    f->max_ms = ms, f->max_bands = s_bands, f->max_kpx = s_px / 1000, f->max_wait_us = s_wait_us;
    f->max_pre_us = s_pre_us, f->max_bg_us = s_bg_us, f->max_draw_us = s_draw_us, f->max_post_us = s_post_us;
    f->max_flush_us = s_flush_us, f->max_bitmap_us = s_bitmap_us;
}

/** B-043: the page's own part of a band, from LVGL's side: where it starts (the band set up since the panel took the
 *  one before) and where it ends (what LVGL draws over it, until the band is handed over). */
static void on_obj_time(lv_event_t *e) {
    const int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN_BEGIN) {
        if (s_band_t0) s_pre_us += (int)(now - s_band_t0), s_band_t0 = 0;
        s_obj_t0 = now;
    } else {
        s_post_t0 = now;
    }
}

/** The display's render and flush (Yay 0.3.4): how long LVGL renders a frame, and of that waits for the panel to take
 *  a band and hands one over (yk_more_stats_t). */
static void on_disp(lv_event_t *e) {
    if (!s.root) return;
    const int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_RENDER_START: s_render_t0 = now; break;
    case LV_EVENT_RENDER_READY: if (s_render_t0) s_render_us += (int)(now - s_render_t0), s_render_t0 = 0; break;
    case LV_EVENT_FLUSH_WAIT_START: s_wait_t0 = now; break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        if (s_wait_t0) s_wait_us += (int)(now - s_wait_t0), s_wait_t0 = 0;
        s_band_t0 = now;
        break;
    case LV_EVENT_FLUSH_START:
        s_flush_t0 = now;
        if (s_post_t0) s_post_us += (int)(now - s_post_t0), s_post_t0 = 0;
        break;
    case LV_EVENT_FLUSH_FINISH: if (s_flush_t0) s_flush_us += (int)(now - s_flush_t0), s_flush_t0 = 0; break;
    default: break;
    }
}

static void on_delete(lv_event_t *e) {
    (void)e;
    direct_end();  // B-043: LVGL draws what comes next
    for (int h = 0; h < DISC_N; h++)
        heap_caps_free(s_dir.ring[h]), s_dir.ring[h] = NULL;
    lv_display_t *d = lv_display_get_default();
    if (d) {
        lv_display_remove_event_cb_with_user_data(d, on_refr, NULL);
        lv_display_remove_event_cb_with_user_data(d, on_disp, NULL);
    }
    if (s.timer) lv_timer_delete(s.timer);
    if (s.canvas) lv_obj_delete(s.canvas);  // before the masks it last drew onto
    for (int i = 0; s.app && i < s.n; i++)
        for (int g = 0; g < GLYPHS; g++) {
            if (s.app[i].glyph[g].buf) lv_draw_buf_destroy(s.app[i].glyph[g].buf);
            if (s.app[i].ico[g].buf) lv_draw_buf_destroy(s.app[i].ico[g].buf);
        }
    heap_caps_free(s.icon_tmp);
    heap_caps_free(s.icon_px);
    heap_caps_free(s.planes);
    for (int h = 0; s.disc && h < DISC_N; h++) {
        heap_caps_free(s.disc[h]);
        if (s.arrow[h]) lv_draw_buf_destroy(s.arrow[h]);
    }
    heap_caps_free(s.disc);
    for (int i = 0; i < 2; i++)
        if (s.line[i].buf) lv_draw_buf_destroy(s.line[i].buf);
    heap_caps_free(s.app);
    memset(&s, 0, sizeof(s));
}

// ---------------------------------------------------------------- open, close

void yk_more_psram_floor(size_t bytes) { s_floor = bytes; }

bool yk_more_open(lv_obj_t *parent, const yk_more_item_t *items, int n, yk_more_cb_t cb, void *ctx) {
    if (!parent) return false;
    yk_more_close();
    const int64_t t_start = esp_timer_get_time();
    memset(&s_stats, 0, sizeof(s_stats));
    s_frame_sum_us = s_bands_sum = s_px_sum = s_draw_sum = 0;
    s_layout_sum = s_render_sum = s_disc_sum = s_icon_sum = s_wait_sum = s_flush_sum = 0;
    s_ready_us = s_render_t0 = s_wait_t0 = s_flush_t0 = 0;
    memset(&s_fstats, 0, sizeof(s_fstats));
    memset(s_hist, 0, sizeof(s_hist));
    s_slow_n = 0;
    s_pre_sum = s_bg_sum = s_post_sum = s_bitmap_sum = 0;
    s_dir.on = s_dir.all = s_dir.drawing = false;  // B-043: the switch and the rings (freed at close) kept
    s_dir.n = 0, s_dir.still_at = 0, s_dir.frames = s_dir.begins = s_dir.ends = s_dir.fails = 0;
    if (n < 0 || !items) n = 0;
    if (n > YK_MORE_MAX) n = YK_MORE_MAX;
    s.app = heap_caps_calloc(LV_MAX(n, 1), sizeof(app_t), MALLOC_CAP_SPIRAM);  // (0.3.10: YK_MORE_MAX, 16 KB more at 20)
    s.disc = heap_caps_calloc(1, 2 * DISC_N * sizeof(void *) + DISC_N * sizeof(edge_t) + EDGE_INK, MALLOC_CAP_SPIRAM);
    if (!s.app || !s.disc) {
        heap_caps_free(s.app), heap_caps_free(s.disc);
        memset(&s, 0, sizeof(s));
        return false;
    }
    s.arrow = (lv_draw_buf_t **)(s.disc + DISC_N);
    for (int i = 0; i < n; i++) {
        app_t *a = &s.app[i];
        snprintf(a->slug, sizeof(a->slug), "%s", items[i].slug ? items[i].slug : "");
        snprintf(a->name, sizeof(a->name), "%s", items[i].name && items[i].name[0] ? items[i].name : a->slug);
        yk_first_char(items[i].glyph && items[i].glyph[0] ? items[i].glyph : a->name, a->first);
        a->where = items[i].where;
        a->current = items[i].current;
        a->preview = items[i].preview;
        a->update = items[i].update;
        a->recommended = items[i].recommended && items[i].where == YK_MORE_CLOUD;
        a->bytes = items[i].size;
        a->eta_s = items[i].eta_s;
        a->icon = items[i].icon;
        a->icon_color = items[i].icon_color & 0xFFFFFF;
        a->color = items[i].icon_rgb565a8;
        a->builtin = items[i].icon_builtin && !a->color;
    }
    s.n = n;
    s.colour = yk_more_items_colour(items, n);  // one at least in colour (0.3.10)
    s_stats.colour = s.colour;
    s.cb = cb;
    s.ctx = ctx;
    for (int g = 0; g < GLYPHS; g++) s.glyph_font[g] = cjk_font_get(GLYPH_PX[g]);
    // No title any more (0.1.18): the middle one's name is up there. 24 and 22: body sizes Yay has anyway.
    s.name_font = cjk_font_get(24);
    s.state_font = cjk_font_get(22);

    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, YK_CX * 2, YK_CY * 2);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(YK_PAPER), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_gesture_bubble(root, false);  // a drag here is not the page's swipe
    lv_obj_set_clickable(root, true);
    lv_obj_add_event_cb(root, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(root, on_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(root, on_pressing, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(root, on_release, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(root, on_click, LV_EVENT_CLICKED, NULL);
    yk_ui_own_taps(root);  // its CLICKED settles a drag too: not for yk_ui_taps_strict (F-1018)
    lv_obj_add_event_cb(root, on_delete, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(root, on_obj_time, LV_EVENT_DRAW_MAIN_BEGIN, NULL);  // B-043
    lv_obj_add_event_cb(root, on_obj_time, LV_EVENT_DRAW_POST_END, NULL);
    s.root = root;
    s.canvas = lv_canvas_create(root);
    lv_obj_set_hidden(s.canvas, true);
    s.focus = s.from = 0;
    s.k = 1;
    yk_more_offset_for(0, &s.ox, &s.oy);
    for (int i = 0; i < n; i++) s.app[i].boxed = app_box(i, &s.app[i].box);  // drawn with the whole page, first
    frame_at();  // (a snapshot draws it without a refresh of the display)
    s.timer = lv_timer_create(tick, FRAME_MS, NULL);
    lv_timer_pause(s.timer);
    lv_display_t *d = lv_display_get_default();
    if (d) {
        lv_display_add_event_cb(d, on_refr, LV_EVENT_REFR_START, NULL);
        lv_display_add_event_cb(d, on_refr, LV_EVENT_REFR_READY, NULL);
        static const lv_event_code_t DISP[] = {LV_EVENT_RENDER_START, LV_EVENT_RENDER_READY, LV_EVENT_FLUSH_WAIT_START,
                                               LV_EVENT_FLUSH_WAIT_FINISH, LV_EVENT_FLUSH_START, LV_EVENT_FLUSH_FINISH};
        for (size_t k = 0; k < sizeof(DISP) / sizeof(DISP[0]); k++) lv_display_add_event_cb(d, on_disp, DISP[k], NULL);
    }
    // Every disc an app passes through as it moves (made while drawing, a big one would cost a frame ~1 ms).
    for (int d = YK_MORE_SIZE_FAR; d <= YK_MORE_SIZE_0; d += 2) disc_mask(d / 2);
    // The first characters of those shown now; the rest while nothing moves. In colour (Yay 0.3.4, 固件总策划 12-03:
    // its first frame was 338 ms, then 302-306 with the first ring) only the middle one: the others are drawn from
    // their 64 x 64 until prep_step makes them, nearest first.
    for (int i = 0; i < n; i++) {
        float x, y;
        yk_more_at(yk_more_place(i), s.ox, s.oy, &x, &y);
        if (!yk_more_shown(x, y) || (s.colour && s.app[i].color && i != 0)) continue;
        face_mask(i, yk_more_size_class(yk_more_size(yk_more_apart(i, 0))), true);
    }
    s.prep = n > 0;
    if (s.prep) lv_timer_resume(s.timer);
    set_lines();
    s.line_opa[0] = s.line_opa[1] = 255;  // the first name is there with the page, not faded in
    s.opened_us = t_start;
    s_stats.setup_ms = (int)((esp_timer_get_time() - t_start) / 1000);
    ESP_LOGI(TAG, "open: %d apps, setup %d ms, %s, icons %u KB", n, s_stats.setup_ms, s.colour ? "colour" : "one colour",
             (unsigned)(s.icon_bytes / 1024));
    return true;
}

void yk_more_close(void) {
    if (s.root) lv_obj_delete(s.root);  // on_delete clears `s`
}

bool yk_more_is_open(void) { return s.root != NULL; }

int yk_more_focus(void) { return s.root ? s.focus : -1; }

void yk_more_on_focus(yk_more_focus_cb_t cb, void *ctx) {
    s_focus_cb = cb;
    s_focus_ctx = ctx;
}

bool yk_more_tap(int index) {
    if (!s.root || index < 0 || index >= s.n) return false;
    float x, y;
    yk_more_at(yk_more_place(index), s.ox, s.oy, &x, &y);
    if (!yk_more_shown(x, y)) return false;
    tapped(index);
    return true;
}

bool yk_more_drag(int dx, int dy) {
    if (!s.root || s.pressed) return false;
    s.moving = s.shaking = false;
    s.k = 1, s.from = s.focus;
    s.press_ox = s.ox, s.press_oy = s.oy;
    s.dev_dx = dx, s.dev_dy = dy;
    s.dev_drag = s.dragging = true;
    s.t0 = lv_tick_get();
    lv_timer_resume(s.timer);
    return true;
}

bool yk_more_hold(int dx, int dy) {
    if (!s.root) return false;
    if (!s.dragging) {
        s.moving = s.shaking = s.dev_drag = false;
        s.press_ox = s.ox, s.press_oy = s.oy;
        s.dragging = true;
    }
    float ox = s.press_ox + (float)dx, oy = s.press_oy + (float)dy;
    yk_more_clamp(s.n, &ox, &oy);
    s.ox = ox, s.oy = oy;
    follow_focus();
    invalidate_band();
    direct_after(false);
    return true;
}

bool yk_more_let_go(void) {
    if (!s.root || !s.dragging || s.pressed) return false;
    s.dragging = false;
    move_to(yk_more_nearest(s.n, s.ox, s.oy));
    return true;
}

void yk_more_stats(yk_more_stats_t *out) { *out = s_stats; }

/** Objects shown (not hidden) among o's children from `from` on. */
static int shown_from(lv_obj_t *o, int from) {
    int k = 0;
    const int n = o ? (int)lv_obj_get_child_count(o) : 0;
    for (int i = from < 0 ? 0 : from; i < n; i++) k += !lv_obj_is_hidden(lv_obj_get_child(o, i));
    return k;
}

void yk_more_frame_hist(uint32_t out[YK_MORE_HIST_MS]) { memcpy(out, s_hist, sizeof(s_hist)); }

int yk_more_slow_frames(int from, yk_more_slow_t *out, int max) {
    int k = 0;
    for (int i = from < 0 ? 0 : from; i < s_slow_n && i < YK_MORE_SLOW_MAX && k < max; i++) out[k++] = s_slow[i];
    return s_slow_n;
}

void yk_more_frame_stats(yk_more_frame_stats_t *out) {
    *out = s_fstats;
    out->direct = !s_dir.off, out->direct_frames = s_dir.frames, out->direct_begins = s_dir.begins;
    out->direct_ends = s_dir.ends, out->direct_fails = s_dir.fails;
    lv_obj_t *parent = s.root ? lv_obj_get_parent(s.root) : NULL;
    out->over = parent ? shown_from(parent, (int)lv_obj_get_index(s.root) + 1) : 0;
    out->over_top = shown_from(lv_layer_top(), 0);
    out->over_sys = shown_from(lv_layer_sys(), 0);
}

void yk_more_dev_direct(int on) {
    s_dir.off = !on;
    if (s_dir.off) direct_end();
}

int yk_more_dev_direct_check(int *max_diff, int box[4]) {
    *max_diff = 0;
    box[0] = BOARD_LCD_H_RES, box[1] = BOARD_LCD_V_RES, box[2] = box[3] = -1;
    if (!s.root || s_dir.on) return -1;
    lv_draw_buf_t *snap = lv_snapshot_take(s.root, LV_COLOR_FORMAT_RGB565);  // LVGL's drawing of it, as it is
    const int rows = 24, w = BOARD_LCD_H_RES;
    uint8_t *strip = heap_caps_malloc((size_t)w * rows * 2, MALLOC_CAP_SPIRAM);
    if (!snap || !strip || snap->header.w < (uint32_t)w || snap->header.h < BOARD_LCD_V_RES) {
        if (snap) lv_draw_buf_destroy(snap);
        heap_caps_free(strip);
        return -1;
    }
    const uint16_t paper = lv_color_to_u16(lv_color_hex(YK_PAPER));
    int diff = 0;
    for (int y = 0; y < BOARD_LCD_V_RES; y += rows) {  // a direct frame's drawing of it, a strip at a time
        const int h = LV_MIN(rows, BOARD_LCD_V_RES - y);
        uint16_t *p = (uint16_t *)strip;
        for (int j = 0; j < w * h; j++) p[j] = paper;
        lv_draw_buf_init(&s_dir.buf, w, h, LV_COLOR_FORMAT_RGB565, w * 2, strip, (uint32_t)w * rows * 2);
        memset(&s_dir.layer, 0, sizeof(s_dir.layer));
        s_dir.layer.draw_buf = &s_dir.buf;
        s_dir.layer.color_format = LV_COLOR_FORMAT_RGB565;
        s_dir.layer.buf_area = (lv_area_t){0, y, w - 1, y + h - 1};
        s_dir.layer._clip_area = s_dir.layer.buf_area;
        s_dir.drawing = true;
        draw_page(&s_dir.layer);
        s_dir.drawing = false;
        for (int r = 0; r < h; r++) {
            const uint16_t *a = (const uint16_t *)(snap->data + (size_t)(y + r) * snap->header.stride), *b = p + r * w;
            for (int x = 0; x < w; x++) {
                if (a[x] == b[x]) continue;
                const int dr = abs((a[x] >> 11) - (b[x] >> 11)) * 8, dg = abs(((a[x] >> 5) & 63) - ((b[x] >> 5) & 63)) * 4,
                          db = abs((a[x] & 31) - (b[x] & 31)) * 8;
                *max_diff = LV_MAX(*max_diff, LV_MAX(dr, LV_MAX(dg, db)));
                diff++;
                box[0] = LV_MIN(box[0], x), box[1] = LV_MIN(box[1], y + r);
                box[2] = LV_MAX(box[2], x), box[3] = LV_MAX(box[3], y + r);
            }
        }
    }
    lv_draw_buf_destroy(snap);
    heap_caps_free(strip);
    return diff;
}

void yk_more_dev_halo(int opa) {
    s_halo_opa = (uint8_t)(opa < 0 ? YK_MORE_HALO_OPA : opa > 255 ? 255 : opa);
    if (s.root) lv_obj_invalidate(s.root);
}
