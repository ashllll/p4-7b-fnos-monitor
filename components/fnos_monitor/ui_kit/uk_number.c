/* Numeric transitions inherit lv_label: native text/layout/audits stay authoritative. */
#include "uk.h"
#include "third_party/lumen/lm_anim.h"
#include "src/widgets/label/lv_label_private.h"
#include "src/core/lv_obj_class_private.h"
#include "src/misc/lv_text_private.h"
#include "src/misc/lv_area_private.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

typedef struct glyph_layer {
    struct glyph_layer *next;
    uint32_t cp, delay;
    int key;
    bool presented;
    float x, y, alpha, from_y, from_alpha, to_y, to_alpha;
    float vy, va, from_vy, from_va;
} glyph_layer_t;
/* Negative precision denotes the compact scientific notation used by rate labels. */
typedef struct { double value; int8_t precision; uint8_t suffix_at; } decimal_t;
enum { COUNT_DURATION_MS=480, ROLL_MS=320, ROLL_FRAME_MS=40, ROLL_FIRST_MS=50, LIVE_SAMPLE_MS=1000, ROLL_STAGGER_MS=30, ROLL_COLUMNS=8 };
typedef struct {
    lv_label_t label;
    glyph_layer_t *layers;
    const lv_font_t *font;
    uint32_t started, span, duration;
    int32_t reserve_width;
    union {
        struct { decimal_t origin, endpoint, painted; };
        struct { uint32_t roll_start[ROLL_COLUMNS]; char outgoing[ROLL_COLUMNS], incoming[ROLL_COLUMNS+1]; };
    };
    uint32_t count_ms;
    bool active, sync_next, single_step, rolling;
} number_label_t;
static bool motion_enabled = true;
/* 展示节拍：整屏读数在同一拍落地，所以状态是全局的一份。收成一个结构，
   自检换绑自己的一份（beat_test_begin），不再逐字段 save/restore 生产状态。 */
typedef struct { bool enabled, open, started, sample, sampled; uint32_t at, sample_at; } number_beat_t;
static number_beat_t live_beat = { .enabled = true, .open = true };
static number_beat_t *beat = &live_beat;
#ifdef FNOS_UI_TESTING
static number_beat_t test_beat;
/* 自检借一条独立节拍：生产节拍原样留着，测试怎么折腾都碰不到它。 */
static void beat_test_begin(void)
{
    test_beat = (number_beat_t){ .enabled = true, .open = true };
    beat = &test_beat;
}
static void beat_test_end(void)
{
    beat = &live_beat;
}
#endif
#define NUMBER_TRANSITION_MS LV_MIN(UK_NUMBER_MS,160U)
static size_t layer_bytes;
static uk_number_stats_t stats;
#ifdef FNOS_UI_TESTING
/* Exercise the caller's NULL-return contract; this does not disable LVGL's
   allocator assertion or simulate recoverable allocator exhaustion. */
static bool test_animation_failure;
static lv_anim_t *number_anim_start(const lv_anim_t *a)
{
    if (test_animation_failure) { test_animation_failure=false; return NULL; }
    return lv_anim_start(a);
}
#else
#define number_anim_start lv_anim_start
#endif
void uk_number_stats(uk_number_stats_t *out)
{
    if (out) { *out=stats; out->bytes=layer_bytes; }
}
static void count_fallback(uint32_t *counter)
{
    if (*counter != UINT32_MAX) (*counter)++;
}
static void number_event(const lv_obj_class_t *cls, lv_event_t *e);
static void number_destroy(const lv_obj_class_t *cls, lv_obj_t *obj);
static void number_step(void *obj, int32_t elapsed);
static const lv_obj_class_t number_class = {
    .base_class=&lv_label_class, .event_cb=number_event, .destructor_cb=number_destroy,
    .instance_size=sizeof(number_label_t), .width_def=LV_SIZE_CONTENT,
    .height_def=LV_SIZE_CONTENT, .name="uk_number_label"
};

/* Logical readings publish immediately on the selected presentation beat. */
static bool has_reading(const char *text)
{
    bool digit=false;
    for (const unsigned char *s=(const unsigned char *)text;*s;s++) {
        if (*s=='\n' || *s=='\r') return false;
        if (*s>='0' && *s<='9') digit=true;
    }
    return digit;
}
/* A unit, sign, device name, or status change is semantic: publish it immediately. */
static bool same_numeric_structure(const char *a, const char *b)
{
    for (;;) {
        while (*a>='0' && *a<='9') a++;
        while (*b>='0' && *b<='9') b++;
        if (*a!=*b) return false;
        if (!*a) return true;
        a++; b++;
    }
}
static void clear_layers(lv_obj_t *obj)
{
    number_label_t *n=(number_label_t *)obj;
    /* 无事可清就直接走：uk_set_text() 每个标签每个数据帧都会走到这里，而结尾那句
       lv_obj_invalidate() 会把整个标签标脏 —— 文本没变也照标，纯属白烧刷新。
       （拖动期间 ui_tick 提前返回，所以这条只省 idle/稳态的功。） */
    if (!n->layers && !n->active) return;
    lv_anim_delete(obj,number_step);
    while (n->layers) {
        glyph_layer_t *next=n->layers->next;
        layer_bytes-=sizeof *n->layers;
        lv_free(n->layers); n->layers=next;
    }
    n->active=false;
    n->rolling=false;
    if (n->reserve_width) {
        n->reserve_width=0;
        lv_obj_refresh_self_size(obj);
    }
    lv_obj_invalidate(obj);
}
void uk_number_settle(lv_obj_t *obj)
{
    if (obj && lv_obj_get_class(obj)==&number_class) clear_layers(obj);
}
void uk_number_motion_enable(bool enabled)
{
    motion_enabled=enabled;
    uk_meter_motion_enable(enabled);
}
bool uk_number_live_sample(uint32_t now)
{
    beat->sample = !beat->sampled || now - beat->sample_at >= LIVE_SAMPLE_MS;
    if (beat->sample) {
        beat->sampled = true;
        beat->sample_at = now;
    }
    return beat->sample;
}
void uk_meter_set_live(lv_obj_t *obj, int32_t value, bool live)
{
    if (live && motion_enabled && UK_NUMBER_MS && !UK_NUMBER_REDUCED && !uk_motion_reduced() &&
        beat->sampled && !beat->sample && obj && lv_obj_is_visible(obj)) return;
    uk_meter_set(obj, value, live);
}
void uk_number_refresh_begin(void)
{
#if UK_NUMBER_PRESENT_MS == 0
    beat->open=true;
#else
    if (!beat->enabled || UK_NUMBER_PRESENT_MS==0) {
        beat->open=true;
        return;
    }
    uint32_t now=lv_tick_get();
    beat->open=beat->sample || !beat->started || lv_tick_elaps(beat->at)>=UK_NUMBER_PRESENT_MS;
    if (beat->open) {
        beat->started=true;
        beat->at=now;
    }
#endif
}
bool uk_number_presentation_open(void)
{
    return !beat->enabled || UK_NUMBER_PRESENT_MS==0 || beat->open;
}
lv_obj_t *uk_number_label_create(lv_obj_t *parent)
{
    lv_obj_t *obj=lv_obj_class_create_obj(&number_class,parent);
    if (!obj) return NULL;
    lv_obj_class_init_obj(obj);
    return obj;
}
static void number_destroy(const lv_obj_class_t *cls, lv_obj_t *obj)
{
    (void)cls;
    ((number_label_t *)obj)->reserve_width=0;
    clear_layers(obj);
}
/* Ramp to cruising speed over the first eighth and brake over the last.
   Integrating the two ramps leaves duration - ramp milliseconds at cruise
   and ramp / 2 milliseconds of displacement from the inherited velocity. */
typedef struct { float cruise_time, cruise_weight, initial_time, initial_weight; } roll_step_t;

static roll_step_t roll_step(float elapsed, float duration)
{
    float ramp=duration/8.f;
    if (elapsed<ramp) {
        float fraction=elapsed/ramp;
        float cruise_time=.5f*elapsed*fraction;
        return (roll_step_t){cruise_time,fraction,elapsed-cruise_time,1.f-fraction};
    }
    float remaining=duration-elapsed;
    if (remaining<ramp) {
        float fraction=remaining/ramp;
        return (roll_step_t){duration-ramp-.5f*remaining*fraction,fraction,.5f*ramp,0};
    }
    return (roll_step_t){elapsed-.5f*ramp,1,.5f*ramp,0};
}

static float roll_value(float start, float initial_speed, float target, float duration,
                        roll_step_t step, float *speed)
{
    float cruise=(target-start-initial_speed*duration/16.f)/(duration*7.f/8.f);
    *speed=initial_speed*step.initial_weight+cruise*step.cruise_weight;
    return start+initial_speed*step.initial_time+cruise*step.cruise_time;
}
static bool sample_layers(number_label_t *n, uint32_t elapsed, bool *settled)
{
    uint32_t sampled=UINT32_MAX;
    roll_step_t step={0};
    bool changed=false, done=true;
    float radius=n->font ? (float)lv_font_get_line_height(n->font)*UK_NUMBER_BLUR_PCT/100 : 0.f;
    for (glyph_layer_t *g=n->layers;g;g=g->next) {
        int32_t oy=(int32_t)lroundf(g->y);
        int32_t oa=(int32_t)(LV_OPA_COVER*LV_CLAMP(0.f,g->alpha,1.f));
        int32_t ob=(int32_t)lroundf(radius*(1.f-LV_CLAMP(0.f,g->alpha,1.f)));
        uint32_t local=elapsed<=g->delay ? 0 : elapsed-g->delay;
        /* Paired glyphs at the same local time share one response. */
        if (local>=n->duration) {
            g->y=g->to_y; g->alpha=g->to_alpha;
            g->vy=g->va=0;
        } else {
            if (local!=sampled) { step=roll_step(local,n->duration); sampled=local; }
            g->y=roll_value(g->from_y,g->from_vy,g->to_y,n->duration,step,&g->vy);
            g->alpha=roll_value(g->from_alpha,g->from_va,g->to_alpha,n->duration,step,&g->va);
        }
        if (g->alpha<0 || g->alpha>1) { g->alpha=LV_CLAMP(0,g->alpha,1); g->va=0; }
        int32_t ny=(int32_t)lroundf(g->y);
        int32_t na=(int32_t)(LV_OPA_COVER*LV_CLAMP(0.f,g->alpha,1.f));
        int32_t nb=(int32_t)lroundf(radius*(1.f-LV_CLAMP(0.f,g->alpha,1.f)));
        if (ny!=oy || na!=oa || nb!=ob) changed=true;
        int32_t ty=(int32_t)lroundf(g->to_y);
        int32_t ta=(int32_t)(LV_OPA_COVER*LV_CLAMP(0.f,g->to_alpha,1.f));
        if (elapsed<=g->delay || ny!=ty || na!=ta ||
            fabsf(g->vy)>.02f || fabsf(g->va)>.001f) done=false;
    }
    if (settled) *settled=done;
    return changed;
}
static bool parse_decimal(const char *text, decimal_t *out)
{
    const char *p=text+(*text=='-');
    if (*p<'0' || *p>'9' || (*p=='0' && p[1]>='0' && p[1]<='9')) return false;
    while (*p>='0' && *p<='9') p++;
    int precision=0;
    if (*p=='.') {
        const char *digits=++p;
        while (*p>='0' && *p<='9') p++;
        if (p==digits || p-digits>6) return false;
        precision=(int)(p-digits);
    }
    if (*p=='e' || *p=='E') {
        p++;
        if (*p=='-' || *p=='+') p++;
        if (*p<'0' || *p>'9') return false;
        while (*p>='0' && *p<='9') p++;
        precision=-1;
    }
    if (p-text>24 || strlen(p)>20 || strpbrk(p,"0123456789.:\n\r")) return false;
    double v=strtod(text,NULL);
    if (!isfinite(v) || fabs(v)>INT32_MAX) return false;
    *out=(decimal_t){v,(int8_t)precision,(uint8_t)(p-text)};
    return true;
}

static void format_reading(double value, int precision, const char *suffix, char text[48])
{
    if (precision<0) snprintf(text,48,"%.2g%s",value,suffix);
    else snprintf(text,48,"%.*f%s",precision,value,suffix);
}

static int8_t segment_precision(const number_label_t *n,double value)
{
    int8_t lo=LV_MIN(n->origin.precision,n->endpoint.precision);
    int8_t hi=LV_MAX(n->origin.precision,n->endpoint.precision);
    if (lo==hi || lo<0) return lo;
    /* Keep the finer endpoint's digit columns until a new integer place needs one. */
    double fine=fabs(n->origin.precision==hi ? n->origin.value : n->endpoint.value);
    double carry=10;
    while (fine>=carry) carry*=10;
    while (hi>lo && fabs(value)>=carry-.5*pow(10.0,-hi)) { hi--; carry*=10; }
    return hi;
}

static void number_step(void *obj, int32_t elapsed)
{
    if (!motion_enabled || !lv_obj_is_visible(obj)) {
        clear_layers(obj);
        return;
    }
    number_label_t *n=obj;
    if (!n->layers) {
        uint32_t age=lv_tick_elaps(n->started);
        if (n->rolling && strlen(lv_label_get_text(obj)) != strlen(n->incoming)) {
            clear_layers(obj);
            return;
        }
        if (age>=n->span || (uint32_t)elapsed>=n->span) {
            clear_layers(obj);
            return;
        }
        if (n->rolling) age -= age % ROLL_FRAME_MS;
        if (n->count_ms == age) return;
        n->count_ms = age;
        lv_obj_invalidate(obj);
        return;
    }
    bool settled=false;
    bool changed=sample_layers(n,(uint32_t)elapsed,&settled);
    if ((uint32_t)elapsed>=n->span || settled) clear_layers(obj);
    else if (changed) lv_obj_invalidate(obj);
}
static int char_count(const char *text)
{
    int count=0; uint32_t i=0;
    while (text[i]) { lv_text_encoded_next(text,&i); count++; }
    return count;
}
static glyph_layer_t *add_layer(number_label_t *n, int key, uint32_t cp, float x, float y, float alpha)
{
    if (sizeof(glyph_layer_t)>UK_NUMBER_BUDGET_BYTES ||
        layer_bytes>UK_NUMBER_BUDGET_BYTES-sizeof(glyph_layer_t)) {
        count_fallback(&stats.budget_fallbacks); return NULL;
    }
    glyph_layer_t *g=uk_alloc(sizeof *g);
    if (!g) { count_fallback(&stats.allocation_fallbacks); return NULL; }
    layer_bytes+=sizeof *g;
    stats.peak_bytes=LV_MAX(stats.peak_bytes,layer_bytes);
    *g=(glyph_layer_t){.next=n->layers,.key=key,.cp=cp,
        .x=x,.y=y,.alpha=alpha,.to_y=y,.to_alpha=alpha};
    n->layers=g;
    return g;
}
static bool seed_layers(lv_obj_t *obj, const char *text)
{
    number_label_t *n=(number_label_t *)obj;
    int key=-char_count(text); uint32_t i=0; float x=0;
    int32_t spacing=lv_obj_get_style_text_letter_space(obj,0);
    while (text[i]) {
        uint32_t cp=lv_text_encoded_next(text,&i), j=i;
        uint32_t next=text[j] ? lv_text_encoded_next(text,&j) : 0;
        if (!add_layer(n,key++,cp,x,0,1)) return false;
        x+=lv_font_get_glyph_width(n->font,cp,next)+spacing;
    }
    return true;
}
/* 换字后内容区还能有多宽。SIZE_CONTENT 的盒子若被 min_width 托住
   （KPI 的固定读数宽度），盒子不会随文字收窄，退场字形仍放得下。 */
static int32_t content_width_after(lv_obj_t *obj, const lv_point_t *new_size)
{
    if (lv_obj_get_style_width(obj,0)!=LV_SIZE_CONTENT) return lv_obj_get_content_width(obj);
    int32_t chrome=lv_obj_get_style_pad_left(obj,0)+lv_obj_get_style_pad_right(obj,0)+
                   2*lv_obj_get_style_border_width(obj,0);
    int32_t min_width=lv_obj_get_style_min_width(obj,0);
    if (min_width<0) min_width=0;
    return LV_MAX(min_width,new_size->x+chrome)-chrome;
}
static void start_number_animation(lv_obj_t *obj, number_label_t *n)
{
    lv_anim_t a; lv_anim_init(&a); lv_anim_set_var(&a,obj);
    lv_anim_set_values(&a,0,(int32_t)n->span); lv_anim_set_duration(&a,n->span);
    lv_anim_set_exec_cb(&a,number_step); lv_anim_set_path_cb(&a,lv_anim_path_linear);
    if (!number_anim_start(&a)) {
        count_fallback(&stats.animation_fallbacks);
        clear_layers(obj); /* Native label already has the latest reading. */
    }
}
static void set_number_text(lv_obj_t *obj, const char *text, bool animate, double unit_ratio)
{
    if (!obj) return;
    if (!text) text="";
    if (lv_obj_get_class(obj)!=&number_class) {
        /* 普通文案占刷新的大多数；同文重设会重新分配文本并让对象整块重绘。 */
        if (strcmp(lv_label_get_text(obj),text)) lv_label_set_text(obj,text);
        return;
    }
    number_label_t *n=(number_label_t *)obj;
    if (n->rolling) clear_layers(obj);
    const char *old=lv_label_get_text(obj);
    const lv_font_t *font=lv_obj_get_style_text_font(obj,0);
    bool enabled=animate && motion_enabled && !UK_NUMBER_REDUCED && !uk_motion_reduced() && NUMBER_TRANSITION_MS>0 &&
        lv_obj_is_visible(obj);
    if (enabled && unit_ratio==1 && (!n->active || n->font==font) && !strcmp(old,text)) { n->sync_next=false; return; }
    decimal_t from,to;
    bool scalar=enabled && parse_decimal(old,&from) && parse_decimal(text,&to) &&
        !strcmp(old+from.suffix_at,text+to.suffix_at);
    bool eligible=enabled && (scalar || (unit_ratio==1 && has_reading(old) && has_reading(text) &&
        same_numeric_structure(*old=='-' ? old+1 : old,*text=='-' ? text+1 : text))) &&
        (!n->active || n->font==font);
    if (!eligible) {
        n->sync_next=!enabled; /* A live first value consumes the prefill bypass. */
        /* 值没变就别动图层栈、也别碰 lv_label_set_text：每次刷新都会给几十个
           数字重播一遍，clear_layers + 文本布局实测把每拍刷新推到 100 ms 量级，
           而这些调用里绝大多数数字跟上一拍一模一样。 */
        if (!n->active && !strcmp(old,text)) return;
        clear_layers(obj);
        if (strcmp(old,text)) lv_label_set_text(obj,text);
        return;
    }
    if (unit_ratio==1 && !n->sync_next && !uk_number_presentation_open())
        return; /* Keep this batch still; the next shared beat takes the latest target. */
    n->sync_next=false;
    n->font=font;
    if (scalar) {
        if (n->layers) clear_layers(obj);
        bool auto_width=lv_obj_get_style_width(obj,0)==LV_SIZE_CONTENT && !obj->w_layout;
        if (auto_width) {
            lv_point_t size;
            lv_text_get_size(&size,old,font,lv_obj_get_style_text_letter_space(obj,0),0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            n->reserve_width=LV_MAX(n->reserve_width,size.x);
        }
        n->origin=n->active ? n->painted : from;
        if (unit_ratio!=1) {
            n->origin.value*=unit_ratio;
            n->origin.precision=to.precision;
            char converted[48];
            lv_point_t size;
            int32_t spacing=lv_obj_get_style_text_letter_space(obj,0);
            int32_t width=lv_obj_get_content_width(obj);
            if (auto_width) {
                lv_text_get_size(&size,text,font,spacing,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
                width=LV_MAX(width,size.x);
            }
            do {
                format_reading(n->origin.value,n->origin.precision,text+to.suffix_at,converted);
                lv_text_get_size(&size,converted,font,spacing,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
                if (size.x<=width) break;
                if (n->origin.precision<=0) {
                    count_fallback(&stats.mask_fallbacks);
                    clear_layers(obj); lv_label_set_text(obj,text); return;
                }
                n->origin.precision--;
            } while (true);
        }
        n->painted=n->origin;
        n->endpoint=to;
        n->count_ms=0;
        n->span=LV_MIN(UK_NUMBER_MS,COUNT_DURATION_MS);
        int digits=LV_MAX(n->origin.precision,to.precision);
        n->single_step=digits>=0 && fabs(to.value-n->origin.value)*pow(10.0,digits)<1.5;
        if (n->single_step)
            n->span=LV_MIN(n->span,80U);
        n->started=lv_tick_get();
        n->active=true;
        lv_label_set_text(obj,text);
        start_number_animation(obj,n);
        return;
    }
    if (n->active && !n->layers) clear_layers(obj);
    lv_obj_update_layout(obj);
    lv_point_t old_size,new_size;
    int32_t spacing=lv_obj_get_style_text_letter_space(obj,0);
    lv_text_get_size(&old_size,old,font,spacing,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    lv_text_get_size(&new_size,text,font,spacing,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    /* Wrapped/ellipsized text and masks that really shrink use native text.
       A smaller mask cannot retain all outgoing digits without painting over units. */
    if ((lv_obj_get_style_width(obj,0)==LV_SIZE_CONTENT &&
         content_width_after(obj,&new_size)<old_size.x) ||
        old_size.x>lv_obj_get_content_width(obj) || old_size.y>lv_font_get_line_height(font) ||
        (lv_obj_get_style_width(obj,0)!=LV_SIZE_CONTENT && !obj->w_layout &&
         new_size.x>lv_obj_get_content_width(obj))) {
        count_fallback(&stats.mask_fallbacks);
        clear_layers(obj); lv_label_set_text(obj,text); return;
    }
    lv_area_t old_content; lv_obj_get_content_coords(obj,&old_content);
    lv_text_align_t alignment=lv_obj_get_style_text_align(obj,0);
    int32_t old_origin=old_content.x1+(alignment==LV_TEXT_ALIGN_RIGHT ?
        lv_area_get_width(&old_content)-old_size.x : alignment==LV_TEXT_ALIGN_CENTER ?
        (lv_area_get_width(&old_content)-old_size.x)/2 : 0);
    if (n->active) sample_layers(n,lv_tick_elaps(n->started),NULL);
    else if (!seed_layers(obj,old)) { clear_layers(obj); lv_label_set_text(obj,text); return; }
    lv_anim_delete(obj,number_step);
    glyph_layer_t **slot=&n->layers;
    while (*slot) {
        glyph_layer_t *g=*slot;
        if (g->alpha<=0 && g->to_alpha==0) { *slot=g->next; layer_bytes-=sizeof *g; lv_free(g); }
        else slot=&g->next;
    }
    float distance=(float)lv_font_get_line_height(font)*UK_NUMBER_TRAVEL_PCT/100;
    char *old_unit, *new_unit;
    double old_value = strtod(old, &old_unit);
    double new_value = strtod(text, &new_unit);
    if (old_unit != old && new_unit != text && !strcmp(old_unit, new_unit) && new_value > old_value)
        distance = -distance;
    /* Preserve every presented layer during retargeting, including a partially
       faded incoming glyph. No queue of logical values and no restart jump. */
    for (glyph_layer_t *g=n->layers;g;g=g->next) {
        g->presented=true;
        g->from_y=g->y; g->from_alpha=g->alpha;
        g->from_vy=g->vy; g->from_va=g->va;
        g->to_y=distance; g->to_alpha=0; g->delay=0;
    }
    uint32_t i=0, max_delay=0; int key=-char_count(text); float x=0;
#if UK_NUMBER_STAGGER_MS > 0 && UK_NUMBER_MAX_STAGGER_MS > 0
    uint32_t changed=0;
#endif
    while (text[i]) {
        uint32_t cp=lv_text_encoded_next(text,&i), j=i;
        uint32_t next=text[j] ? lv_text_encoded_next(text,&j) : 0;
        glyph_layer_t *found=NULL;
        for (glyph_layer_t *g=n->layers;g;g=g->next)
            if (g->key==key && g->cp==cp && (!found || g->alpha>found->alpha)) found=g;
        uint32_t delay=0;
#if UK_NUMBER_STAGGER_MS > 0 && UK_NUMBER_MAX_STAGGER_MS > 0
        if (!n->active && (!found || found->alpha<.999f || fabsf(found->y)>.01f))
            delay=++changed;
#endif
        if (!found) found=add_layer(n,key,cp,x,-distance,0);
        if (!found) { clear_layers(obj); lv_label_set_text(obj,text); return; }
        found->from_y=found->y; found->from_alpha=found->alpha;
        found->from_vy=found->vy; found->from_va=found->va;
        found->x=x; found->to_y=0; found->to_alpha=1; found->delay=delay;
        /* Pair the outgoing digit with its incoming digit's delay. */
        for (glyph_layer_t *g=n->layers;g;g=g->next)
            if (g->key==key && g!=found) g->delay=delay;

        key++; x+=lv_font_get_glyph_width(font,cp,next)+spacing;
    }
#if UK_NUMBER_STAGGER_MS > 0 && UK_NUMBER_MAX_STAGGER_MS > 0
    for (glyph_layer_t *g=n->layers;g;g=g->next) {
        if (g->delay) g->delay=LV_MIN((changed-g->delay)*UK_NUMBER_STAGGER_MS,UK_NUMBER_MAX_STAGGER_MS);
        max_delay=LV_MAX(max_delay,g->delay);
    }
#endif
    n->duration=NUMBER_TRANSITION_MS;
    n->span=n->duration+max_delay; n->started=lv_tick_get(); n->active=true;
    lv_label_set_text(obj,text); /* Public text is always the actual latest reading. */
    /* Resolve layout only when the box can actually move: min_width keeps the mask
       at the same width across most digit changes even though extents differ. */
    int32_t cw_after=content_width_after(obj,&new_size);
    bool resized=cw_after!=lv_obj_get_content_width(obj) || old_size.y!=new_size.y;
    if (resized) lv_obj_update_layout(obj);
    lv_area_t new_content; lv_obj_get_content_coords(obj,&new_content);
    int32_t new_origin=new_content.x1+(alignment==LV_TEXT_ALIGN_RIGHT ?
        lv_area_get_width(&new_content)-new_size.x : alignment==LV_TEXT_ALIGN_CENTER ?
        (lv_area_get_width(&new_content)-new_size.x)/2 : 0);
    for (glyph_layer_t *g=n->layers;g;g=g->next) if (g->presented) {
        /* A carry can reflow a proportional label. Keep both glyph tracks vertical. */
        if (g->to_alpha==0) g->x+=old_origin-new_origin;
    }
    start_number_animation(obj,n);
}
void uk_number_set_text(lv_obj_t *obj, const char *text, bool animate)
{
    set_number_text(obj,text,animate,1);
}

static unsigned rate_unit_kb(const char *unit)
{
    if (!strcmp(unit,"KB/s")) return 1;
    if (!strcmp(unit,"MB/s")) return 1024;
    if (!strcmp(unit,"GB/s")) return 1024*1024;
    return 0;
}

void uk_number_set_reading(lv_obj_t *value, lv_obj_t *unit, const char *text,
                           const char *unit_text, bool animate)
{
    if (!value || !unit) return;
    if (!text) text = "";
    if (!unit_text) unit_text = "";
    const char *old_unit=lv_label_get_text(unit);
    if (!strcmp(old_unit,unit_text)) {
        set_number_text(value,text,animate,1);
        return;
    }
    unsigned from=rate_unit_kb(old_unit), to=rate_unit_kb(unit_text);
    bool convert=from && to;
    set_number_text(value,text,animate && convert,convert ? (double)from/to : 1);
    uk_number_set_text(unit,unit_text,false);
}

void uk_number_set_live(lv_obj_t *value, lv_obj_t *unit, const char *text,
                        const char *unit_text, bool live)
{
    if (!value) return;
    if (!text) text = "";
    if (!unit_text) unit_text = "";
    number_label_t *n = (number_label_t *)value;
    const char *old = lv_label_get_text(value);
    const lv_font_t *font = lv_obj_get_style_text_font(value, 0);
    size_t len = strlen(text);
    if (!live || !motion_enabled || !UK_NUMBER_MS || !UK_NUMBER_TRAVEL_PCT ||
        UK_NUMBER_REDUCED || uk_motion_reduced() || lv_obj_get_class(value) != &number_class ||
        (n->active && (!n->rolling || n->font != font)) || !lv_obj_is_visible(value) ||
        (unit && strcmp(lv_label_get_text(unit), unit_text)) || len > ROLL_COLUMNS ||
        strlen(old) != len || strspn(text, "0123456789.%") != len ||
        strcspn(old, ".") != strcspn(text, ".") || !same_numeric_structure(old, text)) {
        if (unit) uk_number_set_reading(value, unit, text, unit_text, false);
        else uk_number_set_text(value, text, false);
        return;
    }
    if (!strcmp(old, text)) return;
    if (beat->sampled && !beat->sample) return;
    n->font = font;
    uint32_t now = lv_tick_get();
    /* The S3 task updates before painting, with a 50 ms cap after idle. */
    uint32_t delay = 0, span = 0;
    memset(n->outgoing, 0, sizeof n->outgoing);
    for (size_t i = len; i-- > 0; ) {
        if (old[i] != text[i]) {
            n->outgoing[i] = old[i];
            n->roll_start[i] = now - ROLL_FIRST_MS + delay;
            span = ROLL_MS - ROLL_FIRST_MS + delay;
            delay += ROLL_STAGGER_MS;
        }
    }
    memcpy(n->incoming, text, len+1);
    lv_label_set_text(value, text);
    if (!span) { clear_layers(value); return; }
    n->started = now;
    n->count_ms = 0;
    n->span = (span + ROLL_FRAME_MS - 1) / ROLL_FRAME_MS * ROLL_FRAME_MS;
    n->active = n->rolling = true;
    start_number_animation(value, n);
}

static int32_t digit_origin(const lv_draw_label_dsc_t *label, const lv_area_t *content, const char *text)
{
    lv_point_t size;
    lv_text_get_size(&size, text, label->font, label->letter_space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int32_t space = lv_area_get_width(content) - size.x;
    return content->x1 + (label->align == LV_TEXT_ALIGN_RIGHT ? space :
                         label->align == LV_TEXT_ALIGN_CENTER ? space / 2 : 0);
}

/* Quantize on the OLED's 11-row travel before scaling to the actual ink height. */
static int32_t live_digit_shift(int32_t ms, int32_t height)
{
    float progress = lm_curve(LM_CURVE_OVERSHOOT, (float)ms / ROLL_MS);
    int32_t rows = lroundf(11 * progress);
    return (rows * height + 3) / 7;
}

static void draw_live_digits(lv_layer_t *layer, lv_draw_label_dsc_t d, const lv_area_t *content,
                             const number_label_t *n, const char *text, int32_t height)
{
    int32_t x = digit_origin(&d, content, text);
    int32_t step = (11 * height + 3) / 7;
    d.align = LV_TEXT_ALIGN_LEFT;
    for (size_t i = 0; text[i]; i++) {
        lv_point_t pos = {x, content->y1};
        if (n->outgoing[i]) {
            int32_t ms = (int32_t)(n->started + n->count_ms - n->roll_start[i]);
            if (ms < ROLL_MS) {
                pos.y -= live_digit_shift(ms, height);
                lv_draw_character(layer, &d, &pos, n->outgoing[i]);
                pos.y += step;
            }
        }
        lv_draw_character(layer, &d, &pos, text[i]);
        x += lv_font_get_glyph_width(d.font, text[i], text[i+1]) + d.letter_space;
    }
}

/* Both strings keep their native positions. A glyph shared at the same position is painted once. */
static void draw_digit_blend(lv_layer_t *layer, lv_draw_label_dsc_t d, const lv_area_t *content,
                             const char *old, const char *next, unsigned mix)
{
    const char *text[] = {old, next};
    uint32_t idx[] = {0, 0};
    uint32_t cp[] = {lv_text_encoded_next(old, &idx[0]), lv_text_encoded_next(next, &idx[1])};
    int32_t x[] = {digit_origin(&d, content, old), digit_origin(&d, content, next)};
    lv_opa_t opacity = d.opa;
    d.align = LV_TEXT_ALIGN_LEFT;
    while (cp[0] || cp[1]) {
        int32_t left = !cp[0] ? x[1] : !cp[1] ? x[0] : LV_MIN(x[0], x[1]);
        bool shared = cp[0] == cp[1] && x[0] == x[1];
        for (unsigned k = 0; k < 2; k++) {
            if (!cp[k] || x[k] != left) continue;
            if (!shared || !k) {
                d.opa = shared ? opacity : opacity * (k ? mix : 255 - mix) / 255;
                lv_point_t pos = {left, content->y1};
                if (d.opa) lv_draw_character(layer, &d, &pos, cp[k]);
            }
            uint32_t next_cp = lv_text_encoded_next(text[k], &idx[k]);
            x[k] += lv_font_get_glyph_width(d.font, cp[k], next_cp) + d.letter_space;
            cp[k] = next_cp;
        }
    }
}

static void number_draw(lv_event_t *e)
{
    lv_obj_t *obj=lv_event_get_current_target(e);
    number_label_t *n=(number_label_t *)obj;
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_area_t content; lv_obj_get_content_coords(obj,&content);
    lv_area_t saved=layer->_clip_area, clip;
    lv_area_t window = content;
    int32_t height = 0;
    if (n->rolling) {
        lv_font_glyph_dsc_t zero = {0};
        int32_t line = lv_font_get_line_height(n->font);
        height = line * 7 / 9;
        if (lv_font_get_glyph_dsc(n->font, &zero, '0', 0)) {
            height = zero.box_h;
            /* S3 clips one row above and below the seven ink rows. */
            int32_t top = content.y1 + line - n->font->base_line - zero.ofs_y - height;
            window.y1 = top - (height + 3) / 7;
            window.y2 = top + height - 1 + (height + 3) / 7;
            lv_font_glyph_release_draw_data(&zero);
        }
    }
    if (!lv_area_intersect(&clip,&saved,&window)) return;
    layer->_clip_area=clip;
    lv_draw_label_dsc_t label; lv_draw_label_dsc_init(&label);
    lv_obj_init_draw_label_dsc(obj,0,&label);
    if (n->rolling) {
        draw_live_digits(layer, label, &content, n, n->incoming, height);
        layer->_clip_area=saved;
        return;
    }
    if (!n->layers) {
        const char *suffix = lv_label_get_text(obj) + n->endpoint.suffix_at;
        if (n->single_step) {
            /* No intermediate digit exists: only this last-place change needs a blend. */
            char from[48];
            format_reading(n->origin.value, n->origin.precision, suffix, from);
            unsigned mix = n->count_ms * 255 / n->span;
            draw_digit_blend(layer, label, &content, from, lv_label_get_text(obj), mix);
            n->painted = mix >= 128 ? n->endpoint : n->origin;
        } else {
            char digits[48];
            double v = n->origin.value + (n->endpoint.value - n->origin.value) * n->count_ms / n->span;
            int precision = n->count_ms ? segment_precision(n, v) : n->origin.precision;
            format_reading(v, precision, suffix, digits);
            n->painted = (decimal_t){.value=strtod(digits, NULL), .precision=precision};
            label.text_local = 1;
            label.flag |= LV_TEXT_FLAG_EXPAND;
            label.text = digits;
            lv_draw_label(layer, &label, &content);
        }
        layer->_clip_area=saved;
        return;
    }
    lv_point_t size;
    lv_text_get_size(&size,lv_label_get_text(obj),label.font,label.letter_space,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    int32_t shift=label.align==LV_TEXT_ALIGN_RIGHT ? lv_area_get_width(&content)-size.x :
        label.align==LV_TEXT_ALIGN_CENTER ? (lv_area_get_width(&content)-size.x)/2 : 0;
    float radius=(float)lv_font_get_line_height(label.font)*UK_NUMBER_BLUR_PCT/100;
    for (glyph_layer_t *g=n->layers;g;g=g->next) {
        if (g->alpha<=0) continue;
        lv_draw_label_dsc_t d=label;
        d.align=LV_TEXT_ALIGN_LEFT;
        /* At full travel the row clip reveals each glyph; keep its visible strokes bright. */
        float opacity=g->alpha*(1.f+3.f*UK_NUMBER_TRAVEL_PCT/100.f);
        d.opa=(lv_opa_t)(label.opa*LV_MIN(opacity,1.f));
        lv_point_t pos={content.x1+shift+(int32_t)lroundf(g->x),
                       content.y1+(int32_t)lroundf(g->y)};
        int32_t blur=(int32_t)lroundf(radius*(1-g->alpha));
        /* Five weighted glyph samples approximate a tiny blur without offscreen
           surfaces. All remain clipped to this label, never to adjacent units. */
        if (blur>0) {
            lv_opa_t full=d.opa; d.opa=full/8;
            const lv_point_t taps[]={{-blur,0},{blur,0},{0,-blur},{0,blur}};
            for (unsigned i=0;i<sizeof taps/sizeof taps[0];i++) {
                lv_point_t p={pos.x+taps[i].x,pos.y+taps[i].y}; lv_draw_character(layer,&d,&p,g->cp);
            }
            d.opa=full/2;
        }
        lv_draw_character(layer,&d,&pos,g->cp);
    }
    layer->_clip_area=saved;
}
static void number_event(const lv_obj_class_t *cls, lv_event_t *e)
{
    lv_obj_t *obj=lv_event_get_current_target(e);
    number_label_t *n=(number_label_t *)obj;
    if (lv_event_get_code(e)==LV_EVENT_DRAW_MAIN && n->active) {
        if (n->font==lv_obj_get_style_text_font(obj,0) &&
            (!n->rolling || strlen(lv_label_get_text(obj)) <= ROLL_COLUMNS)) {
            /* Keep the native object background/border; replace only label text. */
            if (lv_obj_event_base(&lv_label_class,e)!=LV_RESULT_OK) return;
            number_draw(e); return;
        }
        clear_layers(obj);
    }
    if (lv_obj_event_base(cls,e)!=LV_RESULT_OK) return;
    if (lv_event_get_code(e)==LV_EVENT_GET_SELF_SIZE && n->reserve_width) {
        lv_point_t *size=lv_event_get_param(e);
        size->x=LV_MAX(size->x,n->reserve_width);
    }
}
#ifdef FNOS_UI_TESTING
#include <assert.h>
static bool test_proportional_glyph(const lv_font_t *font, lv_font_glyph_dsc_t *out,
                                    uint32_t letter, uint32_t next)
{
    (void)font;
    if (!lv_font_get_glyph_dsc(UK_FONT_NUM_32,out,letter,next)) return false;
    if (letter=='8') out->adv_w+=8;
    return true;
}
void uk_number_selfcheck(lv_obj_t *parent)
{
    uk_meter_selfcheck(parent);
    if (UK_NUMBER_REDUCED || UK_NUMBER_MS==0) {
        lv_obj_t *o=uk_number_label_create(parent);
        assert(o);
        lv_obj_set_style_text_font(o,UK_FONT_NUM_32,0);
        lv_obj_set_width(o,200);
        uk_number_set_text(o,"99 MB/s",false); lv_obj_update_layout(o);
        lv_area_t before,after; lv_obj_get_coords(o,&before);
        size_t bytes=layer_bytes;
        uk_number_set_text(o,"100 MB/s",true);
        assert(!strcmp(lv_label_get_text(o),"100 MB/s"));
        number_label_t *n=(number_label_t *)o;
        assert(!n->active && !n->layers && layer_bytes==bytes);
        lv_obj_update_layout(o); lv_obj_get_coords(o,&after);
        assert(before.x1==after.x1 && before.y1==after.y1);
        uk_number_set_text(o,"0 MB/s",true);
        assert(!strcmp(lv_label_get_text(o),"0 MB/s"));
        uk_number_set_text(o,"--",false);
        assert(!strcmp(lv_label_get_text(o),"--"));
        lv_obj_delete(o);
        return;
    }
    beat_test_begin();
    test_beat.enabled=false;   /* 动效自身的回归不参与整屏节拍 */
    lv_obj_t *o=uk_number_label_create(parent);
    assert(o);
    lv_obj_set_style_text_font(o,UK_FONT_NUM_32,0);
    lv_obj_set_width(o,200); /* Retarget continuity uses a stable mask. */
    uk_number_set_text(o,"65%",false); lv_obj_update_layout(o);
    uk_number_set_text(o,"66%",true);
    number_label_t *n=(number_label_t *)o;
    assert(n->active);
    assert(!n->layers);
    assert(n->span<=80);
    number_step(o,(int32_t)n->span);
    assert(!n->active);
    uk_number_set_text(o,"30%",false);
    uk_number_set_text(o,"50%",true);
    lv_refr_now(lv_display_get_default());
    uint32_t mid=n->span*2/5;
    n->started=lv_tick_get()-mid;
    number_step(o,(int32_t)mid);
    lv_refr_now(lv_display_get_default());
    double painted=n->painted.value;
    if (n->span==COUNT_DURATION_MS) assert(painted==38);
    uk_number_set_text(o,"9%",true);
    assert(n->origin.value==painted && n->endpoint.value==9 && !n->layers);
    number_step(o,(int32_t)n->span);
    assert(!n->active);
    uk_number_set_text(o,"9",false);
    uk_number_set_text(o,"100",true);
    assert(n->active && !n->layers);
    uk_number_settle(o);
    uk_number_set_text(o,"99",true);
    assert(n->active && !n->layers && !strcmp(lv_label_get_text(o),"99"));
    uk_number_set_text(o,"-1.5 C",false);
    uk_number_set_text(o,"2.5 C",true);
    {
        lv_refr_now(lv_display_get_default());
        n->started=lv_tick_get()-mid;
        number_step(o,(int32_t)mid);
        lv_refr_now(lv_display_get_default());
        if (n->span==COUNT_DURATION_MS) assert(fabs(n->painted.value-.1)<1e-6);
    }
    uk_number_set_text(o,"01:59",false); lv_obj_update_layout(o);
    uk_test_alloc_fail_after(0); uk_number_set_text(o,"02:00",true);
    assert(uk_test_alloc_was_triggered() && !n->active && !strcmp(lv_label_get_text(o),"02:00"));
    uk_test_alloc_fail_after(-1); uk_alloc_reset();
    uk_number_set_text(o,"101",false);
    uk_number_set_text(o,"102",true); assert(n->active);
    uk_number_settle(o);
    size_t before_bytes=layer_bytes;
    uint32_t before_animation_fallbacks=stats.animation_fallbacks;
    test_animation_failure=true;
    uk_number_set_text(o,"103",true);
    assert(!test_animation_failure && !n->active && !n->layers);
    assert(layer_bytes==before_bytes && !strcmp(lv_label_get_text(o),"103"));
    assert(stats.animation_fallbacks==before_animation_fallbacks+1);
    uk_number_set_text(o,"104",true); assert(n->active);
    uk_number_set_text(o,"1 GB",true); assert(!n->active);
    uk_number_motion_enable(false); uk_number_set_text(o,"2 GB",true); assert(!n->active);
    uk_number_motion_enable(true); uk_number_set_text(o,"3 GB",true); assert(n->active);
    uk_number_motion_enable(false);
    number_step(o,n->duration/3);
    assert(!n->active && !n->layers && !strcmp(lv_label_get_text(o),"3 GB"));
    uk_number_motion_enable(true); uk_number_set_text(o,"4 GB",true); assert(n->active);
    lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
    number_step(o,n->duration/3);
    assert(!n->active && !n->layers && !strcmp(lv_label_get_text(o),"4 GB"));
    lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    uk_number_settle(o);
    lv_obj_set_width(o,LV_SIZE_CONTENT);
    lv_font_t proportional=*UK_FONT_NUM_32;
    proportional.get_glyph_dsc=test_proportional_glyph;
    lv_obj_set_style_text_font(o,&proportional,0);
    uk_number_set_text(o,"88",false); lv_obj_update_layout(o);
    uk_number_stats_t before_stats; uk_number_stats(&before_stats);
    uk_number_set_text(o,"11",true);
    assert(n->active && !n->layers && !strcmp(lv_label_get_text(o),"11"));
    assert(stats.mask_fallbacks==before_stats.mask_fallbacks);
    uk_number_settle(o);
    lv_obj_set_style_text_font(o,UK_FONT_NUM_32,0);
    /* Fill the configured layer budget, then prove clean fallback and recovery. */
    while (add_layer(n,0,'1',0,0,1)) {}
    assert(stats.budget_fallbacks>before_stats.budget_fallbacks);
    assert(layer_bytes<=UK_NUMBER_BUDGET_BYTES);
    uk_number_settle(o); assert(layer_bytes==before_stats.bytes);
    uk_number_set_text(o,"01:59",false); lv_obj_set_width(o,200); lv_obj_update_layout(o);
    uk_number_set_text(o,"02:00",true);
    assert(n->active);
    glyph_layer_t *digit=n->layers;
    assert(digit);
    float fixed_x=digit->x;
    sample_layers(n,n->duration/2,NULL);
    assert(digit->x==fixed_x);
    size_t used=layer_bytes;
    lv_obj_delete(o); assert(layer_bytes<used); /* Destructor must remove in-flight callbacks and layers. */
    uk_test_alloc_fail_after(0);
    assert(!uk_kpi_create(parent,"rate") && uk_alloc_failed());
    uk_kpi_set(NULL,"9.9","MB/s","",-1,true);
    uk_test_alloc_fail_after(-1); uk_alloc_reset();
    uk_kpi_t *k=uk_kpi_create(parent,"rate");
    assert(k);
    lv_obj_set_width(k->box,LV_PCT(100)); lv_obj_set_height(k->box,LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(k->box,0);
    uk_kpi_set(k,"9.9","MB/s","",-1,true); lv_obj_update_layout(parent);
    uk_kpi_set(k,"10.0","MB/s","",-1,true);
    assert(((number_label_t *)k->val)->active);
    /* min_width 托住的读数盒子不随文字变窄，换字后遮罩仍放得下退场字形。 */
    uk_number_settle(k->val);
    uint32_t mask_before=stats.mask_fallbacks;
    uk_kpi_set(k,"9.9","MB/s","",-1,true);
    assert(((number_label_t *)k->val)->active && stats.mask_fallbacks==mask_before);
    uk_number_settle(k->val);
    uk_kpi_set(k,"1.0","GB/s","",-1,true);
    assert(((number_label_t *)k->val)->active && !strcmp(lv_label_get_text(k->unit),"GB/s"));
    /* 行内读数（存储页的卷/阵列/磁盘形态）：第二行是每秒都在变的**数据**，
       它既不能挡住 val 的过渡，自己也要能滑（见 uk_row_set 的 same_reading）。 */
    uk_row_t *r=uk_row_create(parent,false,true);
    assert(r);
    uk_row_set(r,"/vol1","已用 5.4 TB / 总计 7.3 TB · btrfs","75%",NULL,75,0,true);
    lv_obj_update_layout(parent);
    uk_row_set(r,"/vol1","已用 5.5 TB / 总计 7.3 TB · btrfs","76%",NULL,76,0,true);
    assert(((number_label_t *)r->val)->active);
    assert(((number_label_t *)r->name2)->active);
    if (UK_NUMBER_PRESENT_MS>0) {
        /* Zero explicitly opts out of the gate; the reduced profile returns above. */
        LV_LOG_USER("row/KPI retained regression: non-reduced motion and positive presentation beat required");
        assert(!UK_NUMBER_REDUCED && UK_NUMBER_MS>0 && UK_NUMBER_PRESENT_MS>0 && !uk_motion_reduced());
        test_beat.enabled=true;
        test_beat.open=true;
        lv_obj_t *readings[]={r->name2,r->val,k->sub,k->val};
        uk_row_set(r,"/vol1","11","11","MB/s",11,0,false);
        uk_kpi_set(k,"11","MB/s","11",11,false);
        lv_obj_update_layout(parent);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(lv_obj_is_visible(readings[i]));
        assert(lv_obj_is_visible(r->bar) && lv_obj_is_visible(k->bar));
        /* Prime meter state before measuring; no global timer or business tick advances. */
        uk_row_set(r,"/vol1","11","11","MB/s",11,0,true);
        uk_kpi_set(k,"11","MB/s","11",11,true);
        uint32_t idle_anims=lv_anim_count_running();
        /* Growing glyph widths avoid the content-sized mask's deliberate static fallback. */
        uk_row_set(r,"/vol1","12","12","MB/s",12,0,true);
        uk_kpi_set(k,"12","MB/s","12",12,true);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(((number_label_t *)readings[i])->active);
        assert(lv_anim_count_running()==idle_anims+6); /* Four labels and two private meters. */
        test_beat.open=false;
        assert(!uk_number_presentation_open());
        uk_row_set(r,"/vol1","13","13","MB/s",13,0,false);
        uk_kpi_set(k,"13","MB/s","13",13,false);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++) {
            number_label_t *label=(number_label_t *)readings[i];
            assert(!strcmp(lv_label_get_text(readings[i]),"13") && !label->active && !label->layers);
        }
        assert(!strcmp(lv_label_get_text(r->unit),"MB/s") && !strcmp(lv_label_get_text(k->unit),"MB/s"));
        assert(lv_bar_get_value(r->bar)==13*UK_METER_SCALE && lv_bar_get_value(k->bar)==13*UK_METER_SCALE);
        assert(lv_anim_count_running()==idle_anims);
        /* Retained -> live consumes one bypass, then repeated and newer targets obey the beat. */
        uk_row_set(r,"/vol1","14","14","MB/s",14,0,true);
        uk_kpi_set(k,"14","MB/s","14",14,true);
        uint32_t resumed_at=lv_tick_get()-1;
        glyph_layer_t *resumed_layers[4];
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++) {
            number_label_t *label=(number_label_t *)readings[i];
            assert(!strcmp(lv_label_get_text(readings[i]),"14") && label->active);
            label->started=resumed_at;
            resumed_layers[i]=label->layers;
        }
        assert(lv_anim_count_running()==idle_anims+6);
        uk_row_set(r,"/vol1","14","14","MB/s",14,0,true);
        uk_kpi_set(k,"14","MB/s","14",14,true);
        uk_row_set(r,"/vol1","15","15","MB/s",15,0,true);
        uk_kpi_set(k,"15","MB/s","15",15,true);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++) {
            number_label_t *label=(number_label_t *)readings[i];
            assert(!strcmp(lv_label_get_text(readings[i]),"14") && label->active);
            assert(label->started==resumed_at && label->layers==resumed_layers[i]);
        }
        assert(lv_anim_count_running()==idle_anims+6);
        uk_anim_settle(r->row); uk_anim_settle(k->box);
        assert(lv_bar_get_value(r->bar)==14*UK_METER_SCALE && lv_bar_get_value(k->bar)==14*UK_METER_SCALE);
        /* Unit changes during retention publish all fields synchronously, too. */
        uk_row_set(r,"/vol1","15","15","GB/s",15,0,false);
        uk_kpi_set(k,"15","GB/s","15",15,false);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(!strcmp(lv_label_get_text(readings[i]),"15") && !((number_label_t *)readings[i])->active);
        assert(!strcmp(lv_label_get_text(r->unit),"GB/s") && !strcmp(lv_label_get_text(k->unit),"GB/s"));
        assert(lv_bar_get_value(r->bar)==15*UK_METER_SCALE && lv_bar_get_value(k->bar)==15*UK_METER_SCALE);
        assert(lv_anim_count_running()==idle_anims);
        uk_row_set(r,"/vol1","16","16","GB/s",16,0,true);
        uk_kpi_set(k,"16","GB/s","16",16,true);
        assert(lv_anim_count_running()==idle_anims+6);
        /* Hiding an in-flight bar must also settle it; NULL fields still clear text. */
        uk_row_set(r,"/vol1",NULL,NULL,NULL,-1,0,false);
        uk_kpi_set(k,NULL,NULL,NULL,-1,false);
        uk_row_set(NULL,NULL,NULL,NULL,NULL,-1,0,false);
        uk_kpi_set(NULL,NULL,NULL,NULL,-1,false);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(!*lv_label_get_text(readings[i]) && !((number_label_t *)readings[i])->active);
        assert(!*lv_label_get_text(r->unit) && !*lv_label_get_text(k->unit));
        assert(lv_obj_has_flag(r->bar,LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(k->bar,LV_OBJ_FLAG_HIDDEN));
        assert(lv_bar_get_value(r->bar)==16*UK_METER_SCALE && lv_bar_get_value(k->bar)==16*UK_METER_SCALE);
        assert(lv_anim_count_running()==idle_anims);
        uk_row_set(r,"/vol1","17","17","GB/s",17,0,false);
        uk_kpi_set(k,"17","GB/s","17",17,false);
        lv_obj_update_layout(parent);
        assert(lv_obj_is_visible(r->bar) && lv_obj_is_visible(k->bar));
        assert(lv_bar_get_value(r->bar)==17*UK_METER_SCALE && lv_bar_get_value(k->bar)==17*UK_METER_SCALE);
        /* Missing readings recover immediately; the next sample cannot spend a second bypass. */
        uk_row_set(r,"/vol1","--","--","GB/s",0,0,false);
        uk_kpi_set(k,"--","GB/s","--",0,false);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(!strcmp(lv_label_get_text(readings[i]),"--") && !((number_label_t *)readings[i])->active);
        assert(lv_bar_get_value(r->bar)==0 && lv_bar_get_value(k->bar)==0);
        assert(lv_anim_count_running()==idle_anims);
        uk_row_set(r,"/vol1","18","18","GB/s",18,0,true);
        uk_kpi_set(k,"18","GB/s","18",18,true);
        uk_row_set(r,"/vol1","19","19","GB/s",19,0,true);
        uk_kpi_set(k,"19","GB/s","19",19,true);
        for (unsigned i=0;i<sizeof readings/sizeof *readings;i++)
            assert(!strcmp(lv_label_get_text(readings[i]),"18"));
        uk_anim_settle(r->row); uk_anim_settle(k->box);
        assert(lv_bar_get_value(r->bar)==18*UK_METER_SCALE && lv_bar_get_value(k->bar)==18*UK_METER_SCALE);
        uk_row_set(r,"/vol1","18","18","GB/s",18,0,true);
        uk_kpi_set(k,"18","GB/s","18",18,true);
        assert(lv_anim_count_running()==idle_anims); /* A settled target must not restart either meter. */
    } else LV_LOG_USER("row/KPI closed-gate regression not applicable: presentation beat disabled");
    lv_obj_delete(r->row); lv_free(r);
    lv_obj_delete(k->box); lv_free(k);
    if (UK_NUMBER_PRESENT_MS>0) {
        /* 还原成"刚开一拍"的常态，再走节拍抗抖的回归。 */
        test_beat=(number_beat_t){ .enabled=true, .open=true, .started=true, .at=lv_tick_get() };
        lv_obj_t *q=uk_number_label_create(parent), *q2=uk_number_label_create(parent);
        assert(q && q2);
        lv_obj_set_style_text_font(q,UK_FONT_NUM_32,0); lv_obj_set_width(q,200);
        lv_obj_set_style_text_font(q2,UK_FONT_NUM_32,0); lv_obj_set_width(q2,200);
        lv_obj_t *bar=lv_bar_create(parent);
        lv_obj_t *arc=lv_arc_create(parent);
        lv_bar_set_range(bar,0,100*UK_METER_SCALE);
        lv_arc_set_range(arc,0,100*UK_METER_SCALE);
        lv_obj_update_layout(parent);
        assert(lv_obj_is_visible(bar) && lv_obj_is_visible(arc));
        uk_meter_set(bar,10*UK_METER_SCALE,true);
        uk_meter_set(arc,10*UK_METER_SCALE,true);
        test_beat.open=false;
        uk_number_set_text(q,"10",true); /* First valid value, with no prefill. */
        uk_number_set_text(q,"11",true);
        uk_meter_set(bar,11*UK_METER_SCALE,true);
        uk_meter_settle(bar);
        assert(!strcmp(lv_label_get_text(q),"10"));
        assert(lv_bar_get_value(bar)==10*UK_METER_SCALE);
        uk_number_set_text(q,"10",false); lv_obj_update_layout(q);
        uk_number_set_text(q2,"20",false); lv_obj_update_layout(q2);
        number_label_t *qn=(number_label_t *)q, *qn2=(number_label_t *)q2;
        test_beat.started=false;
        uk_number_refresh_begin();
        uk_number_set_text(q,"11",true);
        uk_number_set_text(q2,"21",true);
        uk_meter_set(bar,11*UK_METER_SCALE,true);
        uk_meter_set(arc,11*UK_METER_SCALE,true);
        assert(qn->active && qn2->active);
        uk_number_settle(q); uk_number_settle(q2);
        uk_number_refresh_begin();
        uk_number_set_text(q,"12",true);
        uk_number_set_text(q2,"22",true);
        uk_meter_set(bar,12*UK_METER_SCALE,true);
        uk_meter_set(arc,12*UK_METER_SCALE,true);
        uk_meter_settle(bar);
        uk_meter_settle(arc);
        assert(lv_bar_get_value(bar)==11*UK_METER_SCALE);
        assert(lv_arc_get_value(arc)==11*UK_METER_SCALE);
        assert(!qn->active && !qn2->active);
        assert(!strcmp(lv_label_get_text(q),"11") && !strcmp(lv_label_get_text(q2),"21"));
        test_beat.at=lv_tick_get()-UK_NUMBER_PRESENT_MS;
        uk_number_refresh_begin();
        uk_number_set_text(q,"13",true);
        uk_number_set_text(q2,"23",true);
        uk_meter_set(bar,13*UK_METER_SCALE,true);
        uk_meter_set(arc,13*UK_METER_SCALE,true);
        uk_meter_settle(bar); uk_meter_settle(arc);
        assert(lv_bar_get_value(bar)==13*UK_METER_SCALE);
        assert(lv_arc_get_value(arc)==13*UK_METER_SCALE);
        assert(qn->active && qn2->active);
        lv_obj_t *unit=lv_label_create(parent);
        assert(unit);
        if (UK_NUMBER_TRAVEL_PCT) {
            /* S3 OLED: 7 ink rows, 11 rows of travel, one row of overshoot. */
            static const int8_t frames[][9] = {
                {6,9,11,12,12,11,11,11,11},
                {3,7,10,11,12,12,11,11,11},
                {0,4,8,10,11,12,12,11,11},
            };
            for (int rank = 0; rank < 3; rank++)
                for (int frame = 0; frame < 9; frame++) {
                    int ms = ROLL_FIRST_MS + frame * ROLL_FRAME_MS - rank * ROLL_STAGGER_MS;
                    int px = live_digit_shift(ms, 25);
                    assert(px == (frames[rank][frame] * 25 + 3) / 7);
                }
            uk_number_set_live(q, unit, "19.9", "%", false);
            assert(uk_number_live_sample(UINT32_MAX - 500));
            uk_number_set_live(q, unit, "20.0", "%", true);
            assert(qn->rolling && qn->span == 360 && !qn->outgoing[2]);
            assert(qn->roll_start[0] - qn->roll_start[1] == 30);
            assert(qn->roll_start[1] - qn->roll_start[3] == 30);
            uint32_t first = qn->roll_start[3];
            assert(qn->started - first == 50);
            uk_number_set_live(q, unit, "20.0", "%", true);
            for (uint32_t ms = 83; ms < 1000; ms += 83) {
                assert(!uk_number_live_sample(UINT32_MAX - 500 + ms));
                uk_number_set_live(q, unit, "20.1", "%", true);
                assert(!strcmp(lv_label_get_text(q), "20.0"));
                assert(qn->roll_start[3] == first && qn->outgoing[3] == '9');
            }
            number_step(q, 360);
            assert(!qn->active && !uk_number_live_sample(498));
            uk_number_set_live(q, unit, "20.2", "%", true);
            assert(!strcmp(lv_label_get_text(q), "20.0"));
            assert(uk_number_live_sample(499));
            uk_number_set_live(q, unit, "20.7", "%", true);
            assert(qn->rolling && qn->outgoing[3] == '0' && !strcmp(qn->incoming, "20.7"));
            uk_number_set_live(q, unit, "9.9", "%", true);
            assert(!qn->active && !strcmp(lv_label_get_text(q), "9.9"));
            uk_number_set_live(q, unit, "9.8", "%", true);
            assert(qn->rolling);
            uk_number_set_live(q, unit, "9.7", "MB/s", true);
            assert(!qn->active && !strcmp(lv_label_get_text(unit), "MB/s"));
        }
        uk_number_set_reading(q,unit,"950.0","KB/s",false);
        test_beat.open=false;
        uk_number_set_reading(q,unit,"1.10","MB/s",true);
        assert(!strcmp(lv_label_get_text(q),"1.10") && !strcmp(lv_label_get_text(unit),"MB/s"));
        assert(qn->active && fabs(qn->origin.value-950.0/1024)<1e-6);
        lv_refr_now(NULL);
        uint32_t part=qn->span/2;
        qn->started=lv_tick_get()-part; number_step(q,(int32_t)part); lv_refr_now(NULL);
        double mb=qn->painted.value;
        assert(!part || (mb>.93 && mb<1.1));
        uk_number_set_reading(q,unit,"850.0","KB/s",true);
        assert(qn->active && fabs(qn->origin.value-mb*1024)<1e-6);
        assert(!strcmp(lv_label_get_text(unit),"KB/s"));
        uk_number_set_reading(q,unit,"20","%",true);
        assert(!qn->active && !strcmp(lv_label_get_text(q),"20"));
        test_beat.open=false;
        uk_meter_set(bar,0,false); uk_meter_set(arc,0,false);
        assert(lv_bar_get_value(bar)==0 && lv_arc_get_value(arc)==0);
        uk_meter_set(bar,21*UK_METER_SCALE,true);
        uk_meter_set(arc,21*UK_METER_SCALE,true);
        uk_meter_settle(bar); uk_meter_settle(arc);
        assert(lv_bar_get_value(bar)==21*UK_METER_SCALE);
        assert(lv_arc_get_value(arc)==21*UK_METER_SCALE);
        uk_meter_set(bar,22*UK_METER_SCALE,true);
        uk_meter_set(arc,22*UK_METER_SCALE,true);
        uk_meter_settle(bar); uk_meter_settle(arc);
        assert(lv_bar_get_value(bar)==21*UK_METER_SCALE);
        assert(lv_arc_get_value(arc)==21*UK_METER_SCALE);
        uk_number_set_text(q,"--",false);
        uk_meter_set(bar,0,false); uk_meter_set(arc,0,false);
        uk_number_set_text(q,"30",true);
        uk_meter_set(bar,30*UK_METER_SCALE,true);
        uk_meter_set(arc,30*UK_METER_SCALE,true);
        uk_number_set_text(q,"31",true);
        uk_meter_set(bar,31*UK_METER_SCALE,true);
        uk_meter_set(arc,31*UK_METER_SCALE,true);
        uk_meter_settle(bar); uk_meter_settle(arc);
        assert(!strcmp(lv_label_get_text(q),"30"));
        assert(lv_bar_get_value(bar)==30*UK_METER_SCALE);
        assert(lv_arc_get_value(arc)==30*UK_METER_SCALE);
        uk_row_t *row=uk_row_create(parent,false,true);
        uk_row_set(row,"device A",NULL,"11",NULL,11,0,true);
        lv_obj_update_layout(parent);
        assert(lv_obj_is_visible(row->bar));
        uk_row_set(row,"device A",NULL,"11",NULL,11,0,true);
        uk_row_set(row,"device B",NULL,"12",NULL,12,0,true);
        uk_anim_settle(row->row);
        assert(!strcmp(lv_label_get_text(row->val),"12"));
        assert(lv_bar_get_value(row->bar)==12*UK_METER_SCALE);
        lv_obj_delete(row->row); lv_free(row);
        uk_number_set_reading(q,unit,"--","",false);
        assert(!strcmp(lv_label_get_text(q),"--") && !strcmp(lv_label_get_text(unit),"") && !qn->active);
        /* A synchronous prefill/stale reading must not hold the first live value. */
        uk_number_set_reading(q,unit,"20","KB/s",false);
        uk_number_set_reading(q,unit,"21","KB/s",true);
        assert(!strcmp(lv_label_get_text(q),"21"));
        uk_number_set_reading(q,unit,"22","KB/s",true);
        assert(!strcmp(lv_label_get_text(q),"21")); /* Following samples obey the beat. */
        lv_obj_delete(unit);
        lv_obj_delete(bar);
        lv_obj_delete(arc);
        lv_obj_delete(q); lv_obj_delete(q2);
    }
    beat_test_end();
}
#endif
