// A band of the round screen (the ring between two radii around a centre) as the boxes LVGL is to redraw. A ring's own
// box is the whole screen, so an animation in a ring (ripples, a breathing rim) invalidates its band box by box. B-048:
// Find my Tikpal's boxes began at the centre, LVGL joined them into half the screen and more, and each frame held the
// display's lock past the loop's 50 ms. Pure C (yk_ui_logic.c), host tested (test/test_ui.c test_band).
#pragma once

#include <stdint.h>

/** One box, inclusive, in the screen's pixels. */
typedef struct {
    int32_t x1, y1, x2, y2;
} yk_band_box_t;

/**
 * LVGL keeps 32 areas to redraw a frame (LV_INV_BUF_SIZE) and redraws the whole screen past them: a band's boxes and
 * whatever else moves in that frame together stay under it. Joined by LVGL, 16 boxes of Find my Tikpal's band 199..231
 * are 92,980 pixels (43% of the screen) and of 216..228 64,080 (30%); yk_rim's 8 of 216..228 are 103,332 (48%).
 */
#define YK_BAND_BOXES_MAX 24

/**
 * Box `k` of `n` (0..n-1) of the band from `r_in` to `r_out` around (cx, cy), from 12 o'clock clockwise: the smallest box
 * around that part of the band and a pixel more each way, from the part's own corners and the outermost points where it
 * crosses 12, 3, 6 or 9 o'clock, never grown from the centre. From 5 boxes on none reaches the centre (four quarter boxes
 * meet at it); with n a multiple of 4 they meet at 12, 3, 6 and 9 o'clock and keep furthest off it. An empty box
 * (x2 < x1) for a `k` outside 0..n-1 or `n` outside 1..YK_BAND_BOXES_MAX.
 */
yk_band_box_t yk_band_box(int k, int n, int r_in, int r_out, int cx, int cy);
