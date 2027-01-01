// 「我的应用」 (docs/design/app-ecosystem.md 4.5, the design's round board 3): all of one's apps on a honeycomb,
// opaque over the whole screen. The one in the middle is big (116 px since Yay 0.1.18; 100 before), the first ring 80,
// the second 60, those farther 46 and darker. Autofocus (docs/delivery/2026-10-26-more-autofocus.md, Apple Watch's
// way): sizes, light and a halo go by each app's distance from the middle on the screen, every frame of a drag, and the
// nearest one is the focus as it is dragged; let go, it settles with that one in the middle. A tap (0.1.18: down and up
// on the same app, the finger moving no more than 10 px, held under 1.5 s) on the middle one, or on any app on the
// device (in a slot, in the package cache), reports it (opening or installing it is the caller's); one to download or
// coming soon is brought to the middle first (260 ms). Above the honeycomb (0.1.18, the meeting's item 20: a thumb
// sliding from below never covers them; no title any more), the middle one's name (24) and where it is (22,
// app-ecosystem.md 2: 已装好 · 点一下打开 / 约 20 秒 (the copying) / 约 40 秒, from the last download's speed, or its
// size). A new name fades in (200 ms); while a finger drags, the two lines are dimmed (55 %, 40 %). Each time another
// app comes to the middle, yk_more_on_focus()'s callback hears it (Yay ticks there).
//
// Marks as on the app ring: in a slot none (a coral dot on the upper right when it has a newer version, `update`); in
// the package cache a hollow sage ring on the lower right; to download dimmed to 42 % with the sage download mark; in
// use a sage ring around it. On the app's disc its icon (Yay 0.1.5,
// #531: the store's 64 x 64 A8 in its colour, at 84, 67, 51 or 39 px by the disc's size), or without one the name's
// first character. Since Yay 0.3.4 an icon in colour (`icon_rgb565a8`) is drawn as it is, at the same sizes: the page
// is in colour when every app with an icon has one in colour, else all of it in one colour each (`icon`), never half
// and half (固件总策划 12-02); its icon pictures stay under YK_MORE_ICONS_BUDGET and leave YK_MORE_PSRAM_FLOOR of PSRAM
// free, those far from the middle made when they come near, and when even that cannot be kept to, all of it in one
// colour. Coming soon (即将推出): all of it at 42 %, no mark; the middle one tapped only shakes a little. A
// preview (the store has no stable release of it) looks and reads like any other (Yay 0.1.18: no 预览版 on the screen).
//
// One drawing object over the screen, only while it is open; what each frame repaints is the honeycomb's band (or
// just the lines above it). Under board_lock() (or from LVGL callbacks).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"
#include "yk_apps.h"
#include "yk_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YK_MORE_MAX 64  // apps it shows (the owned list's 64, app-ecosystem.md 1.3 of the delivery)

typedef enum {
    YK_MORE_SLOT,   // in a slot: 在圆屏上
    YK_MORE_CACHE,  // in the package cache: 下载过 · 约 20 秒 (eta_s: the copying), or 下载过
    YK_MORE_CLOUD,  // neither: 要下载 · 约 40 秒 (eta_s), or 要下载 · 3.1 MB (size)
    YK_MORE_SOON,   // not out yet: 即将推出 (tapped in the middle it shakes; no callback)
} yk_more_where_t;

typedef struct {
    const char *slug;
    const char *name;  // NULL: the slug
    yk_more_where_t where;
    bool current;      // the app in use (正在用)
    bool preview;      // only a preview is out (the store's channel); the screen says nothing of it (0.1.18)
    const char *glyph; // the character on its disc; NULL: the name's first
    uint32_t size;     // to download: its image's bytes (0: not known) ...
    int eta_s;         // ... and how long installing it would take, by the last download's speed (0: not measured);
                       // in the package cache: how long the copying takes (0: its size not known)
    const uint8_t *icon;  // its icon, 64 x 64 A8 (yk_catalog.h's YK_ICON_A8), drawn in icon_color; NULL: the first
    uint32_t icon_color;  // character. Read while the page is open: the caller keeps it until yk_more_close()
    bool update;          // in a slot with a newer version: a coral dot on the upper right, as on the app ring (Yay
                          // 0.1.12; added last, as yk_apps_item_t's)
    const uint8_t *icon_rgb565a8;  // its icon in colour (Yay 0.3.4, added last): 64 x 64 LVGL RGB565A8 (the colours,
                                   // little-endian, then the alpha plane), YK_MORE_ICON_RGB565A8_BYTES, drawn as it is;
                                   // NULL: `icon`, else the first character. Give `icon` too (its alpha plane will do):
                                   // the page draws that when it is in one colour. Read while open, as `icon`.
    bool recommended;  // to download (YK_MORE_CLOUD) and recommended to the owner (Yay 0.3.4 第 5 份, added last;
                       // 更多页四圈 2.1 ④): drawn as any to download, the line below 「推荐 · 约 40 秒」 (or 「推荐 ·
                       // 要等一会儿」 not measured). Anywhere else (on the device) it says nothing.
    bool icon_builtin;  // `icon` is for a page in one colour alone (Yay 0.3.4 rc4, added last; 统管 12-08, 固件总策划):
                        // on a page in colour the app has its first character, as one with no icon. The firmware's own
                        // of an app the store no longer lists (作业伙伴, 口语陪练); since 0.3.10 also one whose colour
                        // picture is not here (not fetched yet, no room for it). false: `icon` is drawn there too, in
                        // icon_color (the store gives the app no other). Either way the page is in colour or not by the
                        // others (yk_more_items_colour).
} yk_more_item_t;
#define YK_MORE_ICON_RGB565A8_BYTES (64 * 64 * 3)
#define YK_MORE_ICONS_BUDGET (896u * 1024u)  // the page's icon pictures at most (the caller's own 64 x 64 ones beside them)
#define YK_MORE_PSRAM_FLOOR (1024u * 1024u)  // PSRAM it leaves free as it makes them (yk_more_psram_floor: another)
#define YK_MORE_PSRAM_FLOOR_MONO (256u * 1024u)  // ... those in one colour, never more than those in colour (Yay 0.3.10)

/** The page's apps in the order of the delivery (2026-10-23-more-page.md 1.2): those on the device first (in a slot,
 *  the most recently used first; then `cached`, the package cache's slugs, most recently used first), then the
 *  catalog's that are on neither, in its order, then `extra`'s that are none of those (the apps planned or coming
 *  soon, as given). Since Yay 0.3.3 (B-038) an `extra` that is not YK_MORE_SOON comes only while there is no catalog
 *  (`cat` NULL): with one, an app it does not list cannot be installed from the page, and is left out (one in a slot
 *  is shown as such, as before). The same for a `cached` one (the package cache's on flash or the card's, 0.3.3): with
 *  `cat`, only one it lists (yk_apps_listed, the one rule of both; Yay passes the store's list once fetched that
 *  start, NULL before). One coming soon always comes. Yay, 「更多」, empty slugs and repeats are
 *  skipped; at most `max` (<= YK_MORE_MAX). Names from the
 *  catalog (NULL: not in it, the caller's); `preview` from the catalog's channel; `current` false. Slugs and names
 *  point into the arguments. Pure. */
int yk_more_pick(const yk_apps_slot_t *installed, int n, const char *const cached[], int nc, const yk_catalog_t *cat,
                 const yk_more_item_t *extra, int ne, yk_more_item_t *out, int max);
/** The page's apps from the store's whole list (Yay 0.3.4, 「我的应用」 照 11-12, 固件总策划 12-02), from the middle out:
 *  those on the device (in a slot, the most recently used first; then `cached`, as given: the package cache's and the
 *  card's, most recently used first), then `list`'s others in its order (the service's: those the owner has, those
 *  recommended, the rest; it lists the device's first too). A `cached` one only when `list` has it (an empty list is a
 *  list too), as yk_more_pick since 0.3.3: one the store does not list to this owner cannot be installed from the page
 *  (NOT_IN_STORE; 统管 12-08, rc3). One in a slot always. Without a list (`list` NULL: none fetched this start, no
 *  network) those on the device, all of them. Nothing coming soon, nothing made up. Yay, 「更多」, empty slugs and repeats are
 *  skipped; at most `max` (<= YK_MORE_MAX). An app in the list takes its item there (its name, preview, icons) with
 *  `where` as it is on the device, and `recommended` only while it is to download (0.3.4 第 5 份); one on the device
 *  only has its slug (the caller's to name). Points into the arguments. Pure. */
int yk_more_pick_list(const yk_apps_slot_t *installed, int n, const char *const cached[], int nc,
                      const yk_more_item_t *list, int nl, yk_more_item_t *out, int max);
/** Whether the page with these items is drawn in colour: one at least has an icon in colour. One without does not keep the
 *  others from theirs (Yay 0.3.10, 用户 12-24: 没网时彩色图标就没了; before it every one with an icon had to have it in colour,
 *  and 作业伙伴, taken off the store, kept twenty of them in one colour until the list was fetched): what it has there
 *  instead is icon_builtin's. Pure. */
bool yk_more_items_colour(const yk_more_item_t *items, int n);

/** An estimate in words: 约 10 秒 up to 10, 约 20 … 50 秒 (up to the next ten) to 55, 约 1 分钟 to 89, 约 2 … 9 分钟
 *  (the nearest minute) to 9 min 29 s, then 10 分钟以上; English ~10 s, ~1 min, 10+ min. Returns out. Pure (Yay's
 *  install pages say it as the page does). */
const char *yk_more_eta_text(int eta_s, bool english, char *out, size_t size);

/** An app was tapped to be opened (the middle one, or one on the device anywhere): its index in the items given to
 *  yk_more_open(). The page stays open: the caller closes it (to open or install the app). */
typedef void (*yk_more_cb_t)(int index, void *ctx);

/** Opens it over `parent` (the active screen; its top child), the first item in the middle: `items` in the order
 *  wanted, most relevant first (the first in the middle, the next around it). Copied; at most YK_MORE_MAX. Already
 *  open: replaced. */
bool yk_more_open(lv_obj_t *parent, const yk_more_item_t *items, int n, yk_more_cb_t cb, void *ctx);
/** How much PSRAM its icon pictures leave free, those drawn now (what it makes ahead leaves YK_MORE_PSRAM_FLOOR at the
 *  least): YK_MORE_PSRAM_FLOOR until then and with 0. From the next picture on, kept across opens; under board_lock().
 *  Only added (Yay 0.3.10; YK_API_LEVEL stays): a firmware that keeps a big block of its own (Yay's own buddy, 1.95 MB)
 *  needs less left beside it, and with 1 MB asked for the page had no colour. */
void yk_more_psram_floor(size_t bytes);
/** Takes it away (no callback). Nothing when closed. */
void yk_more_close(void);
bool yk_more_is_open(void);

/** Development (`yay apps tap|drag`): as a finger would, a tap on item `index` (as tapped(): reported, or moved to the
 *  middle), or a drag by (dx, dy) px over 0.3 s, then let go. False when it is not open,
 *  the item is not shown, or a finger is on it. Under board_lock(). */
bool yk_more_tap(int index);
bool yk_more_drag(int dx, int dy);
/** Development (the autofocus prototype's pictures): the honeycomb held dragged by (dx, dy) from where the hold began,
 *  as a finger that has not let go (the nearest one the focus); yk_more_let_go() lets it go (the nearest comes to the
 *  middle). False when it is not open (let go: not held). Under board_lock(). */
bool yk_more_hold(int dx, int dy);
bool yk_more_let_go(void);
/** Development: the halo's opacity (0–255; -1 back to YK_MORE_HALO_OPA's 30 %), for the comparison pictures. */
void yk_more_dev_halo(int opa);
/** The index in the middle (-1: closed). */
int yk_more_focus(void);
/** Another app came to the middle (a drag passing it, a tap bringing it there): its index. On LVGL's task, in the
 *  middle of a drag: be quick (post it on). */
typedef void (*yk_more_focus_cb_t)(int index, void *ctx);
/** Who hears it (NULL: nobody, the default). Kept across opens. Only added (0.1.18): Yay plays the settings dial's
 *  「嗒」 there. */
void yk_more_on_focus(yk_more_focus_cb_t cb, void *ctx);

/** Development: how long opening took and how the frames went since it opened. */
typedef struct {
    int setup_ms;        // inside yk_more_open()
    int first_frame_ms;  // from yk_more_open() to its first frame on the panel
    int frames;          // frames drawn while it moved
    int frame_max_ms;    // the longest of them (render and send)
    int frame_avg_ms;
    int drag_max_ms;     // ... of those while a finger dragged it
    int move_max_ms;     // ... of those while an app moved to the middle
    int bands;           // a frame of those on average: the bands drawn (the display's height each at most) ...
    int kpx;             // ... the thousands of pixels in them ...
    int draw_ms;         // ... and the time drawing the apps and the words in them took (the rest: paper, sending)
    int shown_max;       // most apps drawn in one frame
    int colour;          // (Yay 0.3.4, added last) 1: its icons in colour; 0: in one colour each
    int mono_why;        // ... and why not: 0 as given, 1 no room for them (YK_MORE_ICONS_BUDGET, YK_MORE_PSRAM_FLOOR)
    int icon_kb;         // the most its icon pictures held, KB
    // (Yay 0.3.4, added last; 固件总策划 12-03: where a frame's time goes) a moving frame's on average, µs: working out
    // where each app is (layout: frame_at), LVGL rendering the band (render: the paper, the apps, the words, and its
    // waits for the panel), of that the apps' discs and their icons, waiting for the panel to take a band
    // (flush_wait) and handing one over (flush); the longest time between two frames while moving (gap_max_ms: the
    // display's lock held elsewhere, the tick's work) and prep_step's longest (prep_max_ms)
    int layout_us, render_us, disc_us, icon_us, flush_wait_us, flush_us, gap_max_ms, prep_max_ms;
} yk_more_stats_t;
void yk_more_stats(yk_more_stats_t *out);

/** Development (Yay 0.3.4, added; B-043: 30 apps in colour, every frame of a drag within 33 ms): where a moving frame's
 *  time goes inside LVGL's rendering, µs, on average and the slowest frame's own. A band: LVGL waits for the panel to
 *  take the one before (wait), finds what to draw and sets the band up (pre), fills the page's paper (bg), the page
 *  draws its apps and words (draw), LVGL draws what is over the page and the top and system layers (post), hands the
 *  band to the panel (flush: the bytes swapped, the transfer queued; of that, bitmap: the panel driver's part, when
 *  board_lcd_timing() is on, else 0). What is left of render_us is LVGL's own between bands. over: objects shown over
 *  the page now (after it on its screen, on the top and the system layer). */
typedef struct {
    int frames;
    int render_us, wait_us, pre_us, bg_us, draw_us, post_us, flush_us, bitmap_us;
    int max_ms, max_bands, max_kpx, max_wait_us, max_pre_us, max_bg_us, max_draw_us, max_post_us, max_flush_us,
        max_bitmap_us;
    int over, over_top, over_sys;
    // the frames sent straight to the panel (yk_more_dev_direct): on, how many, the times it began and ended, and
    // went back to LVGL on an error (the first band not had, a send failed)
    int direct, direct_frames, direct_begins, direct_ends, direct_fails;
} yk_more_frame_stats_t;
void yk_more_frame_stats(yk_more_frame_stats_t *out);
/** (Yay 0.3.4, B-043) While the honeycomb moves, the page draws its frames straight into the display's band and
 *  sends them itself (board_direct.h), LVGL's refresh skipped; LVGL draws again once it has been still a moment (the
 *  whole screen, once), as soon as anything of LVGL's is over the page, when it closes, and on any error. On by
 *  default; development: 0 turns it off (through LVGL as before), 1 on again. Under the lock. */
void yk_more_dev_direct(int on);
/** Development (B-043): the page as it is now, drawn the way a direct frame draws it, against LVGL's drawing of it
 *  (a snapshot): the pixels that differ (-1: could not; 0: the same), the most a colour channel differs by (of 255)
 *  and the box they are in (x1, y1, x2, y2). Not while frames are being sent directly. Under the lock. */
int yk_more_dev_direct_check(int *max_diff, int box[4]);
/** (Yay 0.3.4, B-043; BOSS-2 12-05: B-043's line is p99 ≤ 33 ms, the slowest ≤ 40, not one slow frame) the moving
 *  frames since the page opened by their time, a count a millisecond (the last, YK_MORE_HIST_MS - 1: that and longer;
 *  yk_more_hist_pct for p50, p95, p99), and the slow ones (over YK_MORE_SLOW_MS) as they came, the first
 *  YK_MORE_SLOW_MAX: each its time and when (ms since start), to be set beside what else the log had then. Always
 *  kept, in every build (a count a frame, in PSRAM); only development commands say them (Yay's `yay apps soak`).
 *  Under the lock. */
#define YK_MORE_HIST_MS  64
#define YK_MORE_SLOW_MS  33
#define YK_MORE_SLOW_MAX 64
typedef struct {
    uint16_t ms;
    uint32_t at_ms;
} yk_more_slow_t;
void yk_more_frame_hist(uint32_t out[YK_MORE_HIST_MS]);
/** The slow frames from the `from`th on, as many as fit in `max`, into `out`; returns how many there have been. */
int yk_more_slow_frames(int from, yk_more_slow_t *out, int max);
/** The time `pct` percent of the frames in `hist` take at most (p50, p95, p99): `hist` a count a millisecond, n of
 *  them, the last that and longer (yk_more_frame_hist); the smallest such ms; -1 with none. Pure (yk_more_logic.c). */
int yk_more_hist_pct(const uint32_t *hist, int n, int pct);

#ifdef __cplusplus
}
#endif
