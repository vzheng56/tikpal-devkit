// Host tests only (test_apps_middle.c): the LVGL that yk_apps.c calls, as declarations; the test has them draw into a
// small picture of the round screen, so that what a repaint leaves on it can be told.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { int32_t x1, y1, x2, y2; } lv_area_t;
typedef struct { int32_t x, y; } lv_point_t;
typedef struct { float x, y; } lv_point_precise_t;
typedef uint8_t lv_opa_t;
typedef uint32_t lv_color_t;
typedef struct _lv_obj_t lv_obj_t;
typedef struct _lv_indev_t lv_indev_t;
typedef struct _lv_timer_t lv_timer_t;
typedef struct _lv_font_t { int px; } lv_font_t;
typedef struct _lv_layer_t { lv_area_t _clip_area; } lv_layer_t;
typedef struct _lv_event_t { lv_layer_t *layer; } lv_event_t;
typedef struct _lv_image_dsc_t {
    struct { uint32_t magic, cf, w, h, stride; } header;
    uint32_t data_size;
    const uint8_t *data;
} lv_image_dsc_t;
typedef void (*lv_event_cb_t)(lv_event_t *e);
typedef void (*lv_timer_cb_t)(lv_timer_t *t);
typedef enum { LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_CLICKED, LV_EVENT_GESTURE, LV_EVENT_DRAW_MAIN, LV_EVENT_DELETE,
               LV_EVENT_COUNT_ } lv_event_code_t;
typedef enum { LV_DIR_NONE = 0, LV_DIR_LEFT = 1, LV_DIR_RIGHT = 2, LV_DIR_TOP = 4, LV_DIR_BOTTOM = 8 } lv_dir_t;
#define LV_OPA_TRANSP 0
#define LV_OPA_MIN 2
#define LV_OPA_COVER 255
#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))
#define LV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LV_RADIUS_CIRCLE 0x7FFF
#define LV_IMAGE_HEADER_MAGIC 0x19
#define LV_COLOR_FORMAT_RGB565A8 0x14
#define LV_TEXT_ALIGN_CENTER 1
#define LV_LABEL_LONG_DOT 1

typedef struct { lv_color_t bg_color, border_color; lv_opa_t bg_opa, border_opa; int32_t radius, border_width; } lv_draw_rect_dsc_t;
typedef struct { lv_point_t center; uint16_t radius; int32_t width; int start_angle, end_angle; lv_color_t color; lv_opa_t opa;
                 bool rounded; } lv_draw_arc_dsc_t;
typedef struct { lv_point_precise_t p1, p2; int32_t width; lv_color_t color; lv_opa_t opa; int round_start, round_end; } lv_draw_line_dsc_t;
typedef struct { const char *text; const lv_font_t *font; lv_color_t color; lv_opa_t opa; int align; } lv_draw_label_dsc_t;
typedef struct { const void *src; uint16_t scale_x, scale_y; lv_point_t pivot; lv_opa_t opa; } lv_draw_image_dsc_t;
void lv_draw_rect_dsc_init(lv_draw_rect_dsc_t *d);
void lv_draw_arc_dsc_init(lv_draw_arc_dsc_t *d);
void lv_draw_line_dsc_init(lv_draw_line_dsc_t *d);
void lv_draw_label_dsc_init(lv_draw_label_dsc_t *d);
void lv_draw_image_dsc_init(lv_draw_image_dsc_t *d);
void lv_draw_rect(lv_layer_t *layer, const lv_draw_rect_dsc_t *d, const lv_area_t *a);
void lv_draw_arc(lv_layer_t *layer, const lv_draw_arc_dsc_t *d);
void lv_draw_line(lv_layer_t *layer, const lv_draw_line_dsc_t *d);
void lv_draw_label(lv_layer_t *layer, const lv_draw_label_dsc_t *d, const lv_area_t *a);
void lv_draw_image(lv_layer_t *layer, const lv_draw_image_dsc_t *d, const lv_area_t *a);
void lv_draw_arc_get_area(int32_t x, int32_t y, uint16_t radius, int start, int end, int32_t w, bool rounded, lv_area_t *a);
void lv_area_increase(lv_area_t *a, int32_t w, int32_t h);
lv_color_t lv_color_hex(uint32_t c);

lv_layer_t *lv_event_get_layer(lv_event_t *e);

lv_obj_t *lv_obj_create(lv_obj_t *parent);
void lv_obj_delete(lv_obj_t *o);
void lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ctx);
void lv_obj_invalidate_area(lv_obj_t *o, const lv_area_t *a);
void lv_obj_invalidate(lv_obj_t *o);
lv_obj_t *lv_obj_get_parent(lv_obj_t *o);
int32_t lv_obj_get_index(lv_obj_t *o);
uint32_t lv_obj_get_child_count(lv_obj_t *o);
void lv_obj_move_to_index(lv_obj_t *o, int32_t i);
void lv_obj_remove_style_all(lv_obj_t *o);
void lv_obj_set_size(lv_obj_t *o, int32_t w, int32_t h);
void lv_obj_set_width(lv_obj_t *o, int32_t w);
void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y);
void lv_obj_set_scrollable(lv_obj_t *o, bool on);
void lv_obj_set_clickable(lv_obj_t *o, bool on);
void lv_obj_set_gesture_bubble(lv_obj_t *o, bool on);
void lv_obj_set_style_opa(lv_obj_t *o, lv_opa_t opa, int sel);
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t opa, int sel);
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, int sel);
void lv_obj_set_style_radius(lv_obj_t *o, int32_t r, int sel);
void lv_obj_set_style_text_font(lv_obj_t *o, const lv_font_t *f, int sel);
void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t c, int sel);
void lv_obj_set_style_text_align(lv_obj_t *o, int align, int sel);
lv_obj_t *lv_label_create(lv_obj_t *parent);
void lv_label_set_text(lv_obj_t *o, const char *text);
void lv_label_set_long_mode(lv_obj_t *o, int mode);
lv_obj_t *lv_layer_top(void);

lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *ctx);
void lv_timer_delete(lv_timer_t *t);
void lv_timer_set_period(lv_timer_t *t, uint32_t ms);
void lv_timer_reset(lv_timer_t *t);
void lv_timer_set_repeat_count(lv_timer_t *t, int32_t n);
void lv_timer_set_auto_delete(lv_timer_t *t, bool on);
uint32_t lv_tick_get(void);
uint32_t lv_tick_elaps(uint32_t since);

lv_indev_t *lv_indev_active(void);
void lv_indev_get_point(lv_indev_t *i, lv_point_t *p);
lv_dir_t lv_indev_get_gesture_dir(lv_indev_t *i);
void lv_indev_wait_release(lv_indev_t *i);
int32_t lv_font_get_line_height(const lv_font_t *f);
uint16_t lv_font_get_glyph_width(const lv_font_t *f, uint32_t c, uint32_t next);
