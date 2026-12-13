#include "uk.h"
#include "third_party/lumen/lm_anim.h"
#include "uk_spring.h"
#include "src/widgets/bar/lv_bar_private.h"

typedef struct {
    lv_obj_t *obj;
    lm_spring_t spring;
    uint32_t started, integrated;
    bool arc, active, sync_next;
} meter_t;
static bool motion_enabled = true;
enum { METER_FRAME_MS = 40 };

/* Draw on LVGL's actual indicator geometry, including padding and animation.
   No child object or independent position can drift away from the bar. */
static void meter_cursor_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_current_target(e);
    lv_area_t track;
    lv_obj_get_content_coords(obj, &track);
    const lv_bar_t *bar = (const lv_bar_t *)obj;
    lv_area_t cursor = bar->indic_area;
    bool horizontal = lv_area_get_width(&track) >= lv_area_get_height(&track);
    int32_t span = horizontal ? lv_area_get_width(&track) : lv_area_get_height(&track);
    int32_t cross = horizontal ? lv_area_get_height(&track) : lv_area_get_width(&track);
    if (span <= 0 || cross <= 0) return;   // 零尺寸的条没有可画的游标
    /* 游标沿条的方向展开；极窄的条要把游标压到条内，否则
       LV_CLAMP 的上界会小于下界，游标会被画到轨道外面。 */
    int32_t thickness = LV_MIN(LV_MAX(2, cross / 3), span);
    bool reversed = bar->val_reversed ^
        (horizontal && lv_obj_get_style_base_dir(obj, LV_PART_MAIN) == LV_BASE_DIR_RTL);
    if (horizontal) {
        int32_t x = reversed ? cursor.x1 : cursor.x2;
        cursor.x1 = LV_CLAMP(track.x1, x - thickness / 2, track.x2 - thickness + 1);
        cursor.x2 = cursor.x1 + thickness - 1;
        cursor.y1 = track.y1;
        cursor.y2 = track.y2;
    } else {
        int32_t y = reversed ? cursor.y2 : cursor.y1;
        cursor.y1 = LV_CLAMP(track.y1, y - thickness / 2, track.y2 - thickness + 1);
        cursor.y2 = cursor.y1 + thickness - 1;
        cursor.x1 = track.x1;
        cursor.x2 = track.x2;
    }
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    lv_color_t fill = lv_obj_get_style_bg_color(obj, LV_PART_INDICATOR);
    dsc.bg_color = lv_color_eq(fill, uk_c(UK_OFF)) ? uk_c(UK_OFF) : uk_c(UK_T1);
    dsc.bg_opa = lv_obj_get_style_bg_opa(obj, LV_PART_INDICATOR);
    dsc.radius = thickness / 2;
    lv_draw_rect(lv_event_get_layer(e), &dsc, &cursor);
}

static void meter_cursor_attach(lv_obj_t *obj)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(obj); i++)
        if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(obj, i)) == meter_cursor_draw) return;
    lv_obj_add_event_cb(obj, meter_cursor_draw, LV_EVENT_DRAW_MAIN_END, NULL);
}

static void meter_step(void *var, int32_t elapsed);

static void meter_write(meter_t *m, int32_t value)
{
    if (m->arc) lv_arc_set_value(m->obj, value);
    else lv_bar_set_value(m->obj, value, LV_ANIM_OFF);
}
static void meter_snap(meter_t *m)
{
    lv_anim_delete(m, meter_step);
    m->active = false;
    lm_spring_snap(&m->spring, m->spring.target);
    meter_write(m, m->spring.target);
}
static void meter_event(lv_event_t *e)
{
    meter_t *m = lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) {
        lv_anim_delete(m, meter_step);
        lv_free(m);
    }
}
static meter_t *meter_find(lv_obj_t *obj)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(obj); i++) {
        lv_event_dsc_t *d = lv_obj_get_event_dsc(obj, i);
        if (lv_event_dsc_get_cb(d) == meter_event) return lv_event_dsc_get_user_data(d);
    }
    return NULL;
}
static void meter_sample(meter_t *m, uint32_t elapsed)
{
    /* The S3 updates before drawing. Repaint only complete OLED frames. */
    elapsed = LV_MIN(elapsed, 2 * UK_NUMBER_MS);
    if (m->integrated > elapsed) return;
    do {
        lm_spring_update(&m->spring, METER_FRAME_MS / 1000.f);
        m->integrated += METER_FRAME_MS;
    } while (m->integrated <= elapsed && !lm_spring_rest(&m->spring));
    /* LVGL clamps the displayed value. Keep the spring's overshoot intact. */
    meter_write(m, (int32_t)lroundf(m->spring.value));
}
static void meter_step(void *var, int32_t elapsed)
{
    meter_t *m = var;
    if (!motion_enabled || uk_motion_reduced() || !lv_obj_is_visible(m->obj) ||
        (uint32_t)elapsed >= 2*UK_NUMBER_MS) {
        meter_snap(m);
        return;
    }
    meter_sample(m, (uint32_t)elapsed);
    if (lm_spring_rest(&m->spring)) meter_snap(m);
}
void uk_meter_motion_enable(bool enabled) { motion_enabled = enabled; }
void uk_meter_settle(lv_obj_t *obj)
{
    meter_t *m = meter_find(obj);
    if (m && m->active) meter_snap(m);
}
void uk_meter_set(lv_obj_t *obj, int32_t value, bool animate)
{
    if (!obj) return;
    const bool arc = lv_obj_check_type(obj, &lv_arc_class);
    if (!arc) meter_cursor_attach(obj);
    const int32_t lo = arc ? lv_arc_get_min_value(obj) : lv_bar_get_min_value(obj);
    const int32_t hi = arc ? lv_arc_get_max_value(obj) : lv_bar_get_max_value(obj);
    value = LV_CLAMP(lo, value, hi);
    meter_t *m = meter_find(obj);
    bool enabled = animate && motion_enabled && !UK_NUMBER_REDUCED &&
        !uk_motion_reduced() && UK_NUMBER_MS > 0 && lv_obj_is_visible(obj);
    if (!m && enabled) {
        m = uk_alloc(sizeof *m);
        if (m) {
            *m = (meter_t){.obj=obj, .arc=arc};
            lm_spring_init(&m->spring, LM_MOTION_VU_ATTACK, value, .05f);
            if (!lv_obj_add_event_cb(obj, meter_event, LV_EVENT_DELETE, m)) { lv_free(m); m=NULL; }
            /* First valid/visible reading is immediate; don't sweep from fake zero. */
            if (m) { meter_snap(m); return; }
        }
    }
    if (!m) {
        if (arc) lv_arc_set_value(obj, value);
        else lv_bar_set_value(obj, value, LV_ANIM_OFF);
        return;
    }
    if (!enabled) { m->sync_next=true; m->spring.target=value; meter_snap(m); return; }
    if (m->spring.target == value) { m->sync_next=false; return; }
    /* Keep the gauge and its number on one beat; closed batches keep moving
       toward the last presented target, never replay skipped source samples. */
    if (!m->sync_next && !uk_number_presentation_open()) return;
    m->sync_next=false;
    if (m->active) meter_sample(m, lv_tick_elaps(m->started));
    lv_anim_delete(m, meter_step);
    lm_spring_motion(&m->spring, value > m->spring.value ? LM_MOTION_VU_ATTACK : LM_MOTION_VU_RELEASE);
    lm_spring_set(&m->spring, value);
    m->integrated = 0;
    m->started = lv_tick_get();
    m->active = true;
    meter_sample(m, 0);
    if (lm_spring_rest(&m->spring)) { m->active = false; return; }
    lv_anim_t a; lv_anim_init(&a);
    lv_anim_set_var(&a, m);
    lv_anim_set_early_apply(&a, false);
    lv_anim_set_values(&a, 0, 2*UK_NUMBER_MS);
    lv_anim_set_duration(&a, 2*UK_NUMBER_MS);
    lv_anim_set_exec_cb(&a, meter_step);
    lv_anim_set_path_cb(&a, lv_anim_path_linear); /* Clock, not the visible curve. */
    if (!lv_anim_start(&a)) meter_snap(m);
}
int32_t uk_anim_path_damped(const lv_anim_t *a)
{
    uk_spring_response_t r=a->act_time>=a->duration ? (uk_spring_response_t){0} :
        uk_spring_response_for(a->act_time < 0 ? 0 : (uint32_t)a->act_time,
                               a->duration, UK_TELEMETRY_DAMPING, 1.f);
    float velocity;
    return (int32_t)lroundf(uk_spring_value(a->start_value, 0, a->end_value, r, &velocity));
}
#ifdef FNOS_UI_TESTING
#include <assert.h>
void uk_meter_selfcheck(lv_obj_t *parent)
{
    bool saved_motion=motion_enabled;
    motion_enabled=true;
    float v, x=uk_spring_value(0,0,1,uk_spring_response(0,450),&v);
    assert(x==0 && v==0);
    /* Critical damping must remain monotone over every supported duration. */
    for (uint32_t duration=1;duration<=1000;duration++) {
        float previous=0;
        for (uint32_t t=0;t<=duration;t++) {
            x=uk_spring_value(0,0,1,
                uk_spring_response_for(t,duration,UK_TELEMETRY_DAMPING,1),&v);
            assert(x+1e-6f>=previous && x<=1 && v>=0);
            previous=x;
        }
    }
    assert(x>.95f && x<1 && v>0);
    /* Exact integration must not depend on how a frame interval was split. */
    float full_v, full=uk_spring_value(.3f,.002f,.8f,uk_spring_response(600,450),&full_v);
    x=uk_spring_value(.3f,.002f,.8f,uk_spring_response(200,450),&v);
    x=uk_spring_value(x,v,.8f,uk_spring_response(400,450),&v);
    assert(fabsf(x-full)<.00001f && fabsf(v-full_v)<.00001f);
    /* Library branches, reversal energy and dropped frames: partitioning time
       must not change the result, including either side of critical damping. */
    const float ratios[] = {.8f, .85f, .999f, 1.f, 1.001f, 1.2f};
    for (unsigned i=0;i<sizeof ratios/sizeof *ratios;i++) {
        full=uk_spring_value(.3f,-.002f,.8f,
            uk_spring_response_for(470,300,8,ratios[i]),&full_v);
        x=uk_spring_value(.3f,-.002f,.8f,
            uk_spring_response_for(17,300,8,ratios[i]),&v);
        x=uk_spring_value(x,v,.8f,
            uk_spring_response_for(453,300,8,ratios[i]),&v);
        assert(isfinite(x) && isfinite(v));
        assert(fabsf(x-full)<.00001f && fabsf(v-full_v)<.00001f);
    }
    float peak=0;
    for (uint32_t t=0;t<=600;t++) {
        x=uk_spring_value(0,0,1,uk_spring_response_for(t,300,8,.85f),&v);
        peak=LV_MAX(peak,x);
    }
    assert(peak>1.005f && peak<1.007f); /* Restrained ammeter rebound. */
    x=uk_spring_value(.3f,.002f,0,uk_spring_response_for(1,300,8,.85f),&v);
    assert(x>.3f && v>0); /* Reversal preserves momentum, not an instant stop. */
    lv_obj_t *bar=lv_bar_create(parent);
    lv_bar_set_range(bar,0,100*UK_METER_SCALE);
    lv_obj_update_layout(parent);
    uk_meter_set(bar,0,true);
    meter_t *m=meter_find(bar);
    if (UK_NUMBER_REDUCED || UK_NUMBER_MS==0) {
        assert(!m);
        uk_meter_set(bar,8000,true); assert(lv_bar_get_value(bar)==8000);
        lv_obj_delete(bar);
        motion_enabled=saved_motion;
        return;
    }
    assert(m && !m->active);
    uk_meter_set(bar,8000,true); assert(m->active);
    meter_sample(m, 16);
    if (UK_NUMBER_MS >= 80) {
        assert(fabsf(m->spring.value / 8000.f - 1.021920f) < .001f);
        meter_sample(m, 40);
        assert(fabsf(m->spring.value / 8000.f - 1.085736f) < .001f);
    }
    meter_sample(m,UK_NUMBER_MS/3); m->started=lv_tick_get()-UK_NUMBER_MS/3;
    lm_spring_t reversal = m->spring;
    lm_spring_motion(&reversal, LM_MOTION_VU_RELEASE);
    lm_spring_set(&reversal, 2000);
    lm_spring_update(&reversal, .04f);
    uk_meter_set(bar,2000,true);
    assert(m->spring.value == reversal.value && m->spring.vel == reversal.vel);
    uint32_t began=m->started;
    uk_meter_set(bar,2000,true); assert(m->started==began);
    uk_meter_settle(bar); assert(lv_bar_get_value(bar)==2000 && !m->active);
    if (UK_NUMBER_MS >= 80) {
        /* A release from rest is distinct from the moving reversal above. */
        uk_meter_set(bar,8000,true);
        uk_meter_settle(bar);
        uk_meter_set(bar,2000,true);
        meter_sample(m,40);
        assert(fabsf((m->spring.value-2000.f)/6000.f - .663243f) < .001f);
        uk_meter_settle(bar);
    }
    uk_meter_set(bar,9000,true); lv_obj_add_flag(bar,LV_OBJ_FLAG_HIDDEN);
    meter_step(m,10); assert(!m->active && lv_bar_get_value(bar)==9000);
    lv_obj_remove_flag(bar,LV_OBJ_FLAG_HIDDEN);
    uk_meter_set(bar,4000,true); assert(m->active);
    uk_meter_motion_enable(false); meter_step(m,10);
    assert(!m->active && lv_bar_get_value(bar)==4000);
    uk_meter_motion_enable(true);
    uk_meter_set(bar,9000,true);
    uk_motion_set_reduced(true);
    meter_step(m,10);
    assert(!m->active && lv_bar_get_value(bar)==9000);
    uk_motion_set_reduced(false);
    uk_meter_set(bar,1000,true); assert(m->active);
    lv_obj_delete(bar); /* In-flight state and callback must be released together. */
    lv_obj_t *arc=lv_arc_create(parent);
    lv_arc_set_range(arc,0,100*UK_METER_SCALE);
    lv_obj_update_layout(parent);
    uk_test_alloc_fail_after(0); uk_meter_set(arc,3700,true);
    assert(uk_test_alloc_was_triggered() && !meter_find(arc) && lv_arc_get_value(arc)==3700);
    uk_test_alloc_fail_after(-1); uk_alloc_reset();
    uk_meter_set(arc,3700,true); assert(meter_find(arc));
    uk_meter_set(arc,7800,true);
    meter_t *ring = meter_find(arc);
    assert(lv_arc_get_value(arc) == 7890);
    meter_sample(ring, 39); assert(lv_arc_get_value(arc) == 7890);
    meter_sample(ring, 40); assert(lv_arc_get_value(arc) == 8152);
    uk_meter_settle(arc);
    uk_meter_set(arc,100000,true);
    assert(lv_arc_get_value(arc) == 100*UK_METER_SCALE && ring->spring.value > 100*UK_METER_SCALE);
    uk_meter_settle(arc);
    assert(lv_arc_get_value(arc)==100*UK_METER_SCALE);
    uk_meter_set(arc,1700,false); assert(lv_arc_get_value(arc)==1700);
    lv_obj_delete(arc);
    motion_enabled=saved_motion;
}
#endif
