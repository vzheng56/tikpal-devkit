// Host tests only (test_more_page.c): the LVGL that yk_more.c calls. Its draw buffers are real (each its struct and its
// pixels, two allocations as LVGL makes them), so that a wrong one is written past or into nothing here too; the test
// has them, the timer and the page's drawing, on a picture of the round screen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { int32_t x1, y1, x2, y2; } lv_area_t;
typedef struct { int32_t x, y; } lv_point_t;
typedef uint8_t lv_opa_t;
typedef uint32_t lv_color_t;
typedef struct _lv_obj_t lv_obj_t;
typedef struct _lv_indev_t lv_indev_t;
typedef struct _lv_timer_t lv_timer_t;
typedef struct _lv_display_t lv_display_t;
typedef struct _lv_font_t { int px; } lv_font_t;
typedef struct _lv_draw_buf_t {
    struct { uint32_t cf, w, h, stride; } header;
    uint32_t data_size;
    uint8_t *data;
} lv_draw_buf_t;
typedef struct _lv_image_dsc_t { lv_draw_buf_t none; } lv_image_dsc_t;  // (yk_apps.h names it)
typedef struct _lv_layer_t { lv_draw_buf_t *draw_buf; int color_format; lv_area_t buf_area, _clip_area; } lv_layer_t;
typedef enum { LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_CLICKED, LV_EVENT_DRAW_MAIN_BEGIN,
               LV_EVENT_DRAW_MAIN, LV_EVENT_DRAW_POST_END, LV_EVENT_DELETE, LV_EVENT_REFR_START, LV_EVENT_REFR_READY,
               LV_EVENT_RENDER_START, LV_EVENT_RENDER_READY, LV_EVENT_FLUSH_START, LV_EVENT_FLUSH_FINISH,
               LV_EVENT_FLUSH_WAIT_START, LV_EVENT_FLUSH_WAIT_FINISH, LV_EVENT_COUNT_ } lv_event_code_t;
typedef struct _lv_event_t { lv_event_code_t code; lv_layer_t *layer; } lv_event_t;
typedef void (*lv_event_cb_t)(lv_event_t *e);
typedef void (*lv_timer_cb_t)(lv_timer_t *t);
#define LV_OPA_MIN 2
#define LV_OPA_MAX 253
#define LV_OPA_COVER 255
#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))
#define LV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LV_CLAMP(lo, v, hi) LV_MAX(lo, LV_MIN(v, hi))
#define LV_STRIDE_AUTO 0
#define LV_COLOR_FORMAT_A8 0x0E
#define LV_COLOR_FORMAT_RGB565 0x12
#define LV_COLOR_FORMAT_RGB565A8 0x14
#define LV_INDEV_DEF_SCROLL_LIMIT 10

lv_draw_buf_t *lv_draw_buf_create(uint32_t w, uint32_t h, uint32_t cf, uint32_t stride);
void lv_draw_buf_destroy(lv_draw_buf_t *b);
void lv_draw_buf_clear(lv_draw_buf_t *b, const lv_area_t *a);
int lv_draw_buf_init(lv_draw_buf_t *b, uint32_t w, uint32_t h, uint32_t cf, uint32_t stride, void *data, uint32_t size);
lv_draw_buf_t *lv_snapshot_take(lv_obj_t *o, uint32_t cf);

typedef struct { const void *src; lv_opa_t opa; lv_color_t recolor; } lv_draw_image_dsc_t;
void lv_draw_image_dsc_init(lv_draw_image_dsc_t *d);
void lv_draw_image(lv_layer_t *layer, const lv_draw_image_dsc_t *d, const lv_area_t *a);
#define LV_RADIUS_CIRCLE 0x7FFF
typedef struct { lv_color_t bg_color; lv_opa_t bg_opa; int radius; } lv_draw_rect_dsc_t;
void lv_draw_rect_dsc_init(lv_draw_rect_dsc_t *d);
void lv_draw_rect(lv_layer_t *layer, const lv_draw_rect_dsc_t *d, const lv_area_t *a);

static inline int32_t lv_area_get_width(const lv_area_t *a) { return a->x2 - a->x1 + 1; }
static inline uint32_t lv_area_get_size(const lv_area_t *a) {
    return (uint32_t)((a->x2 - a->x1 + 1) * (a->y2 - a->y1 + 1));
}
static inline lv_color_t lv_color_hex(uint32_t c) { return c; }
static inline uint16_t lv_color_to_u16(lv_color_t c) {
    return (uint16_t)((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F));
}

lv_event_code_t lv_event_get_code(lv_event_t *e);
lv_layer_t *lv_event_get_layer(lv_event_t *e);

lv_obj_t *lv_obj_create(lv_obj_t *parent);
void lv_obj_delete(lv_obj_t *o);
void lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ctx);
void lv_obj_invalidate_area(lv_obj_t *o, const lv_area_t *a);
void lv_obj_invalidate(lv_obj_t *o);
lv_obj_t *lv_obj_get_parent(lv_obj_t *o);
int32_t lv_obj_get_index(lv_obj_t *o);
uint32_t lv_obj_get_child_count(lv_obj_t *o);
lv_obj_t *lv_obj_get_child(lv_obj_t *o, int32_t i);
bool lv_obj_is_hidden(lv_obj_t *o);
lv_obj_t *lv_layer_top(void);
lv_obj_t *lv_layer_sys(void);
static inline void lv_obj_remove_style_all(lv_obj_t *o) { (void)o; }
static inline void lv_obj_set_size(lv_obj_t *o, int32_t w, int32_t h) { (void)o, (void)w, (void)h; }
static inline void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y) { (void)o, (void)x, (void)y; }
static inline void lv_obj_set_scrollable(lv_obj_t *o, bool on) { (void)o, (void)on; }
static inline void lv_obj_set_clickable(lv_obj_t *o, bool on) { (void)o, (void)on; }
static inline void lv_obj_set_gesture_bubble(lv_obj_t *o, bool on) { (void)o, (void)on; }
static inline void lv_obj_set_hidden(lv_obj_t *o, bool on) { (void)o, (void)on; }
static inline void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t opa, int sel) { (void)o, (void)opa, (void)sel; }
static inline void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, int sel) { (void)o, (void)c, (void)sel; }

lv_obj_t *lv_canvas_create(lv_obj_t *parent);
void lv_canvas_set_draw_buf(lv_obj_t *o, lv_draw_buf_t *b);
void lv_canvas_init_layer(lv_obj_t *o, lv_layer_t *layer);
void lv_canvas_finish_layer(lv_obj_t *o, lv_layer_t *layer);

lv_display_t *lv_display_get_default(void);
void lv_display_add_event_cb(lv_display_t *d, lv_event_cb_t cb, lv_event_code_t code, void *ctx);
uint32_t lv_display_remove_event_cb_with_user_data(lv_display_t *d, lv_event_cb_t cb, void *ctx);

lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *ctx);
void lv_timer_delete(lv_timer_t *t);
void lv_timer_pause(lv_timer_t *t);
void lv_timer_resume(lv_timer_t *t);
uint32_t lv_tick_get(void);
uint32_t lv_tick_elaps(uint32_t since);

lv_indev_t *lv_indev_active(void);
void lv_indev_get_point(lv_indev_t *i, lv_point_t *p);
int32_t lv_font_get_line_height(const lv_font_t *f);
uint16_t lv_font_get_glyph_width(const lv_font_t *f, uint32_t c, uint32_t next);
