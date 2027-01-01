// The app ring (docs/design/device-controls.md 4, plan P23): a double click in any firmware opens it. Yay sits in
// the middle (r 75); around it up to 5 places on a circle of r 150, clockwise from 12 o'clock every 72 degrees, each a
// dark disc (r 54) with its 64 x 64 icon and nothing else (0.1.18, dev doc 4.7, the user's 方案一: the settings ring is
// the same size). A finger down on a place grows it with a sage ring and dims the others, and the middle says its name in
// Yay's place; down on the middle, its own words ("Tikpal" in the main firmware, "回到 Tikpal" in an extension). The
// app in use has a sage ring (its name sage in the middle); one in the package cache a small hollow sage ring on the disc's lower
// right; one on neither (to download) is dimmed to 42 % with a small sage download mark; one with a newer version
// (`update`, the main firmware's only) a coral dot on the disc's upper right; a place with `phone` a small sage phone
// mark there instead (an extension's own place had it when it had a 应用码, voice-code handoff 2.1②, until 0.1.14:
// the code is the system pull-down's now, and no ring sets it). Since the app ecosystem's
// stage 1 (docs/design/app-ecosystem.md 4.5) the fifth place is 「更多」 (three dots): yk_apps_pick_ring() gives up
// to 4 apps and 「更多」 last; the callback then reports YK_APPS_MORE. From 0.1.6 to 0.1.13 (docs/delivery/2026-10-25-
// settings-u.md 5) 「设置」 (a gear) came after it, on a ring of 6 places every 60 degrees (r 150; r 128 then): apps from 12,
// 「更多」 lower left, 「设置」 upper left. Since 0.1.14 the ring holds apps only (docs/delivery/2026-11-02-system-pulldown.md
// 2: the settings are the main screen's swipe to the left), and yk_apps_pick_ring() no longer gives 「设置」; the 6 places
// are still drawn for items that end with it.
// The background is opaque paper: nothing behind shows through (and LVGL skips drawing what is under it).
//
// Opening: the middle grows from 0.6, the apps fly out from the centre one after another (28 ms apart), about
// 300 ms in all. Closing: back into the centre, 180 ms. Untouched for 8 s it closes by itself. A swipe anywhere on it
// (docs/delivery/2026-10-31-round-screen-gestures.md 5.2, 7) closes it towards the finger (everything slides 160 px
// that way and fades, 200 ms) and is never a tap: wherever the finger lets go, on an app or the one in use, nothing
// is opened or installed. A tap (0.1.18) goes down on an app (the middle, the paper) and lets go on the same one, the
// finger moving no more than 10 px and held under 1.5 s; down on one and up on another, or a slow drag, does nothing.
//
// Objects exist only while it is open (one drawing object and Yay); icons are made in PSRAM when it opens and freed
// when it closes. Where an item gives no icon, the shared app catalog (yk_catalog.h) is asked, then the caller's
// fallback (yk_apps_set_icon_fallback(), Yay 0.3.3); without one the name's first character stands in, a circle turning
// round it while its icon is on its way (`waiting`, Yay 0.3.10), and yk_apps_show() puts the icon there as it comes.
// Opening counts for the hint arrow's rules (yk_hint.h).
//
// What a tap does is the caller's (open the app, go home, install): this only reports it. Call under board_lock()
// (or from LVGL callbacks).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "yk_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YK_APPS_MAX 6
#define YK_APPS_HOME "yay"    // the middle's slug (yaykit_app's YK_APP_HOME_SLUG)
#define YK_APPS_MORE "+more"  // 「更多」, the fifth place: all of one's apps (never an app's slug: those start with a letter)
#define YK_APPS_SETTINGS "+settings"  // 「设置」, the last place: Yay's settings (0.1.6 to 0.1.13; no ring gives it now)
#define YK_APPS_RING_APPS 4   // apps on a ring with 「更多」

typedef struct {
    const char *slug;            // "breathe"; YK_APPS_MORE for 「更多」
    const char *name;            // "呼吸之间"; NULL: the catalog's name, else the slug (「更多」: "更多" / "More")
    bool installed;              // in a slot; false and not `cached`: dimmed, with the download mark
    const lv_image_dsc_t *icon;  // 64 x 64 in any format LVGL draws; NULL: the catalog's icon, else the first character
    bool cached;                 // not in a slot but in the package cache: not dimmed, a hollow sage ring on the disc
    // 0.1.12 (docs/delivery/2026-10-30-yay-0.1.12.md 5), added last so that an app built before keeps its layout
    // (YK_API_LEVEL stays): a coral dot on the disc's upper right. The main firmware sets it on an app in a slot that
    // has a newer version, and on 「设置」 when Tikpal or any app has one; an extension's ring never knows, and leaves it
    // false.
    bool update;
    // The voice-code handoff 2.1② (docs/handoff/2026-11-01-voice-code.md), added last as `update` was: a small phone
    // mark on the disc's upper right, sage with a paper phone (「在手机上打开」: a tap shows its 应用码 for the phone to
    // scan); never with `update`. yaykit_app set it on the extension's own place when its app.json had voiceCode;
    // since 0.1.14 the ring only switches apps (docs/delivery/2026-11-02-system-pulldown.md 8) and nothing sets it.
    bool phone;
    // Yay 0.3.10 (用户 12-22), added last as the two above; the main firmware's, an extension's ring leaves both unset
    // and is as before.
    // `px`: its icon in colour, 64 x 64 RGB565A8 (12,288 bytes: the colours, then the alpha) made by heap_caps_malloc(),
    // before `icon` and the catalog's: one just fetched, or the card's, that the catalog has not. yk_apps_open() and
    // yk_apps_show() take it when they return true (the ring's to dim and to free); on false it is still the caller's.
    // `waiting`: no icon, and it is on its way: a circle turns round the first character till yk_apps_show() brings it.
    // The first character alone, still, when it is false; with an icon it is not looked at.
    uint8_t *px;
    bool waiting;
} yk_apps_item_t;

/** An installed app, from yaykit_app's slot table: its slug and when it was last used (Unix ms; 0 unknown). */
typedef struct {
    const char *slug;
    int64_t used_ms;
} yk_apps_slot_t;

/** The ring's apps in the design's order: the installed ones first, the most recently used first; then the
 *  catalog's apps that are not installed, in its order; at most `max` (<= YK_APPS_MAX). Yay, empty slugs and
 *  repeats are skipped. Slugs and names point into `installed` and `cat` (NULL: no catalog). Returns the count.
 *  Pure (no flash, no LVGL). */
int yk_apps_pick(const yk_apps_slot_t *installed, int n, const yk_catalog_t *cat, yk_apps_item_t *out, int max);
/** The ring with 「更多」 (app-ecosystem.md 4.5): up to YK_APPS_RING_APPS apps, those on the device first (in a slot,
 *  the most recently used first; then `cached`: the package cache's slugs, most recently used first), then the
 *  catalog's that are on neither, in its order; then 「更多」 (YK_APPS_MORE), always, last. Since Yay 0.3.3 a `cached`
 *  one `cat` does not list is left out (yk_apps_listed; the card keeps more than the store's 8): Yay passes the
 *  store's list once fetched that start, NULL before (then every one, as before). Apps only and 「更多」: no
 *  「设置」 since 0.1.14 (system-pulldown.md 2; 0.1.6 to 0.1.13 put YK_APPS_SETTINGS after it). `cached` may be NULL. At
 *  most `max` items, 「更多」 included. Yay, empty slugs and repeats are skipped. Pure. */
int yk_apps_pick_ring(const yk_apps_slot_t *installed, int n, const char *const cached[], int nc,
                      const yk_catalog_t *cat, yk_apps_item_t *out, int max);

/** What was tapped, called once the ring has closed: the item's slug, YK_APPS_HOME for the middle, NULL for the
 *  paper around them, a swipe or 8 s without a touch. Not called after yk_apps_close(). The ring is gone by then: the
 *  callback may open it again, draw a page, or restart. */
typedef void (*yk_apps_cb_t)(const char *slug, void *ctx);

/** Opens the ring over `parent` (the active screen: the ring is its top child; with the screen deleted the ring
 *  goes too, without a callback). `items` in the order shown, clockwise from 12 o'clock (yk_apps_pick() makes the
 *  order the design asks for); at most YK_APPS_MAX are used; fewer stand symmetrically (1: top; 2: upper left and
 *  right; 3: top and the lower pair; 4: all but the top). With 「更多」 last (yk_apps_pick_ring()), it takes the fifth
 *  place (upper left) and the apps the first ones from the top. With 「更多」 and 「设置」 last, the 6 places at r 128:
 *  the apps from the top, 「更多」 at 240 degrees, 「设置」 at 300. `current`: the slug in use (YK_APPS_HOME in Yay).
 *  The items are copied. Already open: closes that one at once (no callback) and opens anew. */
bool yk_apps_open(lv_obj_t *parent, const yk_apps_item_t *items, int n, const char *current, yk_apps_cb_t cb,
                  void *ctx);
/** The open ring, at rest, no finger on a place: yk_apps_show() would go. Under board_lock(). */
bool yk_apps_settled(void);
/** The open ring shows `items` from now on (Yay 0.3.10: an icon came, the card was read), as yk_apps_open() takes them:
 *  the same apps at the same places, only those that look another way are repainted; other apps, laid out again at once,
 *  without a motion. An icon a place already has stays (not read again). Its time without a touch goes on, and so does
 *  yk_apps_note()'s line. False: not now (no ring open, moving, a finger on a place): nothing changed, nothing taken; ask
 *  again a moment later. Under board_lock(), on LVGL's task as yk_apps_open() (it measures the names). */
bool yk_apps_show(const yk_apps_item_t *items, int n);
/** The open ring's middle says `text` in the buddy's place, where a pressed app's name goes (one line or two: broken
 *  at its \n, else at a space when there is one): for `ms` once the ring is at rest, or, 0, until told otherwise; NULL or "": the buddy
 *  again. A name under the finger comes before it. The same words again change nothing, their time neither. Gone with the
 *  ring. Under board_lock(), on LVGL's task. */
void yk_apps_note(const char *text, int ms);
/** Asked before a tap on the open ring does anything (the first setup teaches the swipe on the real ring and nothing there
 *  may open): `slug` as the callback would get it; true keeps the ring open and the tap goes nowhere. NULL, the default:
 *  every tap goes as ever. Only added: an app that does not set it sees no change. Called on LVGL's task. */
typedef bool (*yk_apps_guard_t)(const char *slug, void *ctx);
void yk_apps_set_guard(yk_apps_guard_t guard, void *ctx);

/** Asked for an app's icon where the shared catalog gives none (Yay 0.3.3, B-038: the catalog holds only what the store
 *  lists now, and an app on the device that it does not list drew its first character): `slug`'s 64 x 64 A8 (4096
 *  bytes of coverage, YK_CATALOG_ICON square) with its colour in *color (0xRRGGBB; YK_INK unless set), or NULL: the
 *  first character, as before. The order is the item's own `icon`, the catalog's, this, the first character; 「更多」
 *  and 「设置」 never ask. The ring makes its own copy of the pixels before yk_apps_open() returns (RGB565A8 in PSRAM,
 *  dimmed as a catalog icon is, freed when it closes), so they need last only that long. Called inside yk_apps_open(),
 *  on its task: quick, no LVGL, no flash writes. NULL, the default: the ring as before. Only added (YK_API_LEVEL
 *  stays): an app that does not set it, as no extension does, sees no change. It stays for the next opens. */
typedef const uint8_t *(*yk_apps_icon_fallback_t)(const char *slug, uint32_t *color, void *ctx);
void yk_apps_set_icon_fallback(yk_apps_icon_fallback_t fn, void *ctx);

/** The main firmware's (0.1.14, BOSS-2 11-02): Tikpal itself has a newer version, and the middle carries the apps'
 *  coral update dot on its disc's upper right (as `update` on an app: the main firmware fills it, an extension's ring
 *  never knows and leaves it off, the default). Set before yk_apps_open(); it stays for the next opens. Since the ring
 *  holds no 「设置」 (whose dot said so before), this is where the ring shows it. */
void yk_apps_home_update(bool on);
/** The account's buddy in the middle (0.1.18, dev doc 4.7; the main firmware's: an extension's ring keeps Pip): its pack
 *  (yk_figure.h), copied, its bytes not, on the open ring at once and on every ring from now on; NULL: Pip. The caller
 *  calls it wherever its own screen's buddy changes (the same pack, the same rule for its bytes: kept until another took
 *  its place). Under board_lock(). */
struct yk_figure;
void yk_apps_figure(const struct yk_figure *figure);
/** Yay 0.3.10, 大头先到 (the main firmware's: an extension's ring never knows, and is as before): the middle draws this
 *  picture of the buddy, its chest-up one (a round RGB565A8, about 2 * YK_RINGS_CENTER_R px each way), in place of the
 *  whole buddy, on the open ring at once and on every ring from now on; NULL: the whole one again. `only`: there is no
 *  whole one to draw (its pack has not come): with no picture either the middle is empty, never Pip. The picture is the
 *  caller's and stays as it is until another call took its place (NULL first, to change what the same one points at; its
 *  cache, lv_image_cache_drop, the caller's too). Under board_lock(). */
void yk_apps_head(const lv_image_dsc_t *head, bool only);
/** Closes it without a callback: folding back in 180 ms (`animated`) or at once. Nothing when it is closed. */
void yk_apps_close(bool animated);
/** Open, or still folding back. */
bool yk_apps_is_open(void);
/** (x, y) is on the open ring's paper: on no place and not the middle, the ring not folding back (a tap there closes
 *  it). False when no ring is open. yaykit_app's double tap on the paper (Yay 0.1.21). Under board_lock(). */
bool yk_apps_on_paper(int x, int y);

/** What the screen shows from a tap on the ring until the restart into the other firmware (design 4): 「正在打开」 and
 *  the app's name on black, or 「正在回到」 「Tikpal」 for YK_APPS_HOME (the prototype's), over everything (LVGL's top
 *  layer; touches stop there). `name` NULL: the catalog's, else the slug. Drawn by the next frame: let one pass before
 *  restarting. Under board_lock(). */
void yk_apps_leaving(const char *slug, const char *name);
/** Takes it away again: the restart did not happen (yk_app_open or yk_return_home failed). Under board_lock(). */
void yk_apps_leaving_clear(void);

/** 「回到主屏幕说？」 (device-controls.md 1.3): a hold in an app that has no conversation of its own and did not use
 *  it. No buddy's name since kit 1.10 (it was 「回到 Pip 说？」, the shared YK_PREF_BUDDY's): the user's may be any of
 *  four. A card on paper over the app (the prototype's): 「点屏幕回去 · 短按留下」. A tap anywhere calls back
 *  YK_APPS_HOME; 8 s untouched, NULL; either way it is gone by then. yk_apps_ask_close() (the key: stay) does not call
 *  back. Under board_lock(). */
bool yk_apps_ask(lv_obj_t *parent, yk_apps_cb_t cb, void *ctx);
void yk_apps_ask_close(void);
bool yk_apps_ask_is_open(void);

/** Development: as if `slug` were tapped on the open ring (YK_APPS_HOME the middle, NULL the paper around them; a slug
 *  it does not show counts as the paper), or anywhere on 「回到主屏幕说？」, so the device can be driven without a
 *  finger (`yay ring`). False when neither is open. Under board_lock(). */
bool yk_apps_tap(const char *slug);

/** Development: the ring's layout and the timings of the last open (`st apps` in shared-test). */
typedef struct {
    int setup_ms;      // inside yk_apps_open(): the catalog, the icons, the objects
    int icons_ms;      // ... of which reading and converting the icons
    int icons_cached;  // icons that came from the catalog
    int open_ms;       // from yk_apps_open() to the last app in place
    int frames;        // frames of the opening motion (about 300 ms)
} yk_apps_stats_t;
void yk_apps_stats(yk_apps_stats_t *out);

#ifdef __cplusplus
}
#endif
