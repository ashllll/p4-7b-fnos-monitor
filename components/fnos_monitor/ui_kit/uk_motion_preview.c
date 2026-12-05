#include "uk.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_class_private.h"
#include <math.h>
#include <stdlib.h>

/* A finite diagnostic animation draws into one ordinary LVGL object. */
enum { INTRO_END = 1600, PLAYER_END = 4200, DISPLAY_END = 5400, REEL_END = 7900 };

typedef struct {
    lv_obj_t obj;
    int32_t elapsed;
} motion_preview_t;

static const lv_obj_class_t preview_class = {
    .base_class = &lv_obj_class, .instance_size = sizeof(motion_preview_t), .name = "uk_motion_preview"
};

static float progress(int ms, int start, int duration)
{
    return LV_CLAMP(0.f, (float)(ms - start) / duration, 1.f);
}

static void rect(lv_layer_t *layer, int x, int y, int w, int h, int radius, lv_color_t color)
{
    if (w <= 0 || h <= 0) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color;
    d.radius = radius;
    lv_area_t box = {x, y, x+w-1, y+h-1};
    lv_draw_rect(layer, &d, &box);
}

static void arc(lv_layer_t *layer, int x, int y, int r, int angle, int length, lv_color_t color)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center = (lv_point_t){x, y};
    d.radius = r;
    d.start_angle = angle % 360;
    d.end_angle = (angle + length) % 360;
    d.width = 3;
    d.rounded = true;
    d.color = color;
    lv_draw_arc(layer, &d);
}

static void intro(lv_layer_t *layer, int x, int y, int ms)
{
    const char title[] = "fnOS", subtitle[] = "MONITOR";
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = UK_FONT_CJK_20;
    for (int i = 0; i < 4; i++) {
        float t = progress(ms, i*75, 480);
        int dx = (i-2)*22;
        lv_point_t p = {x + (int)(dx*t), y-23 + (int)((1-t)*(28-90*t))};
        d.color = abs(ms-960-i*65) < 90 ? uk_c(UK_BLUE_TXT) : uk_c(UK_T1);
        d.opa = (lv_opa_t)(255*t);
        lv_draw_character(layer, &d, &p, title[i]);
    }
    int w = (int)(132 * progress(ms, 400, 400));
    rect(layer, x-w/2, y+5, w, 2, 1, uk_c(UK_BLUE_TXT));
    d.font = UK_FONT_CJK_12;
    d.opa = LV_OPA_COVER;
    for (int i = 0; i < 7 && ms >= 620+i*65; i++) {
        lv_point_t p = {x-35+i*10, y+11};
        lv_draw_character(layer, &d, &p, subtitle[i]);
    }
}

static void player(lv_layer_t *layer, int x, int y, int ms)
{
    float t = progress(ms, 0, PLAYER_END-INTRO_END);
    /* Integrated smooth acceleration and coast-down of the platter. */
    int angle = (int)(1080*t*t*(3-2*t));
    lv_color_t ink = uk_c(UK_T1), accent = uk_c(UK_BLUE_TXT);
    float zoom = progress(ms, 0, 280);
    int radius = 11+(int)(18*zoom*(2-zoom));
    rect(layer, x-84-radius, y-radius, 2*radius, 2*radius, radius, uk_c(UK_SURF_S3));
    arc(layer, x-84, y, radius-5, angle, 120, accent);
    arc(layer, x-84, y, radius-9, angle+180, 85, ink);
    float morph = progress(ms, 240, 320) - progress(ms, 1800, 320);
    for (int i = 0; i < 18; i++) {
        int triangle = 18-abs(2*i-17);
        int width = (int)(triangle*(1-morph)+14*morph);
        rect(layer, x-45, y-9+i, width, 1, 0, ink);
        if (morph>0) rect(layer, x-41, y-9+i, (int)(5*morph), 1, 0, uk_c(UK_SURF_S1));
    }
    for (int i = 0; i < 9; i++) {
        float phase = fmodf(ms/430.f+i*.27f, 1.f);
        float envelope = phase < .14f ? phase/.14f : (1-phase)/.86f;
        int h = 3 + (int)(32*envelope);
        rect(layer, x+i*10, y+15-h, 6, h, 2, accent);
        rect(layer, x+i*10, y-22+(int)(8*phase*phase), 6, 2, 1, ink);
    }
    for (int i = 0; i < 19; i++) {
        int h = i==(int)(t*18) ? 8 : i%3 ? 2 : 4;
        rect(layer, x-108+i*12, y+36-h, 2, h, 1, ink);
    }
}

static void display_effect(lv_layer_t *layer, int x, int y, int ms)
{
    float close = progress(ms, 0, 370) - progress(ms, 600, 500);
    int h = 2+(int)(66*(1-close)*(1-close));
    float pinch = progress(ms, 330, 190)-progress(ms, 565, 230);
    int w = 4+(int)(212*(1-pinch));
    rect(layer, x-w/2, y-h/2, w, h, 4, uk_c(UK_BLUE_TXT));
    int r = (int)(27*progress(ms, 830, 330));
    rect(layer, x-r, y-r, 2*r, 2*r, r, uk_c(UK_SURF_S1));
}

/* Show the hold, toggle, focus trail, sheet and toast at device scale. */
static void controls(lv_layer_t *layer, int x, int y, int ms)
{
    lv_color_t ink = uk_c(UK_T1), accent = uk_c(UK_BLUE_TXT);
    float t = progress(ms, 150, 470);
    float lead = 1-(1-t)*(1-t)*(1-t);
    float tail = progress(ms, 275, 540);
    tail = tail*tail*(3-2*tail);
    for (int i=0; i<3; i++)
        rect(layer, x-100+80*i, y-21, 40, 4, 2, uk_c(UK_T3));
    int left = x-100+(int)(160*tail);
    int right = x-60+(int)(160*lead);
    rect(layer, left, y-22, right-left, 6, 3, accent);
    float held = progress(ms, 360, 560);
    rect(layer, x-100, y+17, (int)(100*held), 3, 2, ink);
    float sw = progress(ms, 900, 440);
    float knob = 1-expf(-5*sw)*cosf(8*sw);
    rect(layer, x-102, y-5, 46, 16, 8, uk_c(UK_SURF_S3));
    rect(layer, x-100+(int)(26*knob), y-4, 15+(int)(4*sinf(sw*3.14159f)), 14, 7, accent);
    float sheet = progress(ms, 1250, 400)-progress(ms, 2110, 300);
    if (sheet > 0) {
        int height = (int)(34*sheet);
        rect(layer, x-26, y+22-height, 125, height, 5, uk_c(UK_SURF_S3));
        rect(layer, x+12, y+25-height, 40, 2, 1, ink);
    }
    float toast = progress(ms, 1560, 240)-progress(ms, 2140, 300);
    if (toast > 0)
        rect(layer, x-24, y-32+(int)(toast*10), 100, (int)(10*toast), 5, accent);
}

static void draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_current_target(e);
    int ms = ((motion_preview_t *)obj)->elapsed;
    lv_area_t a;
    lv_obj_get_content_coords(obj, &a);
    int x = (a.x1+a.x2)/2, y = (a.y1+a.y2)/2;
    lv_layer_t *layer = lv_event_get_layer(e);
    if (ms < INTRO_END) intro(layer, x, y, ms);
    else if (ms < PLAYER_END) player(layer, x, y, ms-INTRO_END);
    else if (ms < DISPLAY_END) display_effect(layer, x, y, ms-PLAYER_END);
    else controls(layer, x, y, ms-DISPLAY_END);
    const int cuts[] = {INTRO_END, PLAYER_END, DISPLAY_END};
    for (unsigned i=0; i<sizeof cuts/sizeof cuts[0]; i++) {
        int distance = abs(ms-cuts[i]);
        if (distance >= 100) continue;
        lv_draw_rect_dsc_t fade;
        lv_draw_rect_dsc_init(&fade);
        fade.bg_color = uk_c(UK_SURF_S1);
        fade.bg_opa = (lv_opa_t)(255*(100-distance)/100);
        lv_draw_rect(layer, &fade, &a);
    }
}

static void tick(void *obj, int32_t ms)
{
    ((motion_preview_t *)obj)->elapsed = ms;
    lv_obj_invalidate(obj);
}

void uk_motion_preview_play(lv_obj_t *obj)
{
    lv_anim_delete(obj, tick);
    if (UK_NUMBER_REDUCED || uk_motion_reduced()) { tick(obj, INTRO_END-1); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, tick);
    lv_anim_set_values(&a, 0, REEL_END);
    lv_anim_set_duration(&a, REEL_END);
    if (!lv_anim_start(&a)) tick(obj, INTRO_END-1);
}

lv_obj_t *uk_motion_preview_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_class_create_obj(&preview_class, parent);
    if (!obj) return NULL;
    lv_obj_class_init_obj(obj);
    lv_obj_set_size(obj, LV_PCT(100), 100);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(obj, uk_c(UK_SURF_S1), 0);
    lv_obj_add_event_cb(obj, draw, LV_EVENT_DRAW_MAIN, NULL);
    return obj;
}
