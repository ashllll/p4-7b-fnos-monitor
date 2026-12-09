// uk.h — ui_kit：LVGL 原生自适应 UI 层（替代 kk_ui 的绝对坐标构件）
//
// 设计前提（用户 m01672）：自适应第一优先；不用 kk_ui；全局用 LVGL 原生构件；保证动画。
//
// 与 kk_ui 的根本差别：
//   kk_ui  = 先算几何（kk_metrics_recompute 解出一堆坐标）再 mk_xx(x,y,w,h) 绝对摆放。
//   ui_kit = 只给"语义"（卡片 / 行 / 池 / KPI），几何交给 LVGL flex：
//            - 页面 = flex column，卡片 flex-grow 吃掉余量；
//            - 卡内 = flex column，头部固定、body flex-grow；
//            - 不定长清单 = 自适应池（uk_pool）：按可用宽高解列数，行 flex-grow 把余量变成行高。
//   于是"屏幕多大就用多少"由 LVGL 自己保证，不再需要主机侧解坐标；换分辨率不重算宏。
//
// 只有 LVGL 任务能调本层（红线：非 LVGL 任务只置标志位）。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "uk_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Inventory metadata and formatted text can fail without stopping LVGL.
   Reset/read this flag on the UI thread for each complete refresh. */
void *uk_alloc(size_t size);
void *uk_realloc(void *ptr, size_t size);
void uk_alloc_reset(void);
bool uk_alloc_failed(void);
#ifdef FNOS_UI_TESTING
void uk_test_alloc_fail_after(int successful_allocations);
bool uk_test_alloc_was_triggered(void);
#endif

/* ── 间距阶梯（唯一来源：4/8/12/16/24/32，不许出现阶梯外的值） ───────── */
#define UK_S1 4
#define UK_S2 8
#define UK_S3 12
#define UK_S4 16
#define UK_S5 24
#define UK_S6 32

/* One density across overview, inventory, detail and setup surfaces. */
/* michka 的卡内距是 padding:10px 12px —— 横向比 UK_S2(8) 松一档，纵向略松。
   横向取 12（UK_S3），纵向取 10：卡里的字不贴边，又不至于把卡片撑高。 */
#define UK_CARD_PAD   UK_S3
#define UK_CARD_PAD_V 10
#define UK_CONTENT_GAP UK_S1
#define UK_ROW_PAD_H UK_S2
#define UK_ROW_PAD_V UK_S1

/* Distinct cards breathe more than their internal text; compact displays use one step less. */
/* michka 的卡间距是 8（--f-gap），不是 12：他们的卡更"挨着"，整体像一块板。 */
#define UK_CARD_GAP UK_S2
#define UK_ITEM_GAP (lv_display_get_vertical_resolution(NULL) < UK_SCR_H ? UK_S1 : UK_S2)

/* 12 栅格：一行之内的宽度份额。格子声明自己占几列，列距 = 卡片间距。
   栅格只管"同排谁宽谁窄"，行高仍由内容决定（要等高用 uk_grid_equalize）。 */
#define UK_GRID_COLS 12

/* ── 骨架：页根 / 外壳 ─────────────────────────────────────────────── */
/* 页根：满屏 flex column，底色 UK_BG。所有页面都从这里开始。 */
lv_obj_t *uk_screen(void);

/* 外壳：[顶栏][左 rail | 内容区][状态行]；窄屏 rail 改为底部 dock。
   导航方向由创建时视口与清单首选宽度决定，内容区始终供页面复用。
   rail/head/foot 可为 NULL（不需要）。 */
lv_obj_t *uk_shell(lv_obj_t *scr, lv_obj_t **out_rail, lv_obj_t **out_head, lv_obj_t **out_foot);

/* 内容区里的行容器：flex row、gap UK_S3、flex-grow 1（= kk_layout 的"一行卡片"）。
   grow 传 0 表示按内容自然高（表头/提示行）。 */
lv_obj_t *uk_row_box(lv_obj_t *content, int32_t grow);

/* 12 栅格的一行：列距 UK_CARD_GAP、行高按内容（grow>0 时吃满剩余高度）。
   uk_grid_span() 让格子按"列数份额"分宽（flex grow 值即份额）；span<=0 视为 1。
   uk_grid_equalize() 把一行里可见格子的高度统一成本行最高者（不改宽度）。 */
lv_obj_t *uk_grid_row(lv_obj_t *parent, int32_t grow);
void uk_grid_span(lv_obj_t *item, int32_t span);
void uk_grid_equalize(lv_obj_t *row);

/* ── 卡片 ─────────────────────────────────────────────────────────── */
/* 卡片：flex column；返回卡片本身，body 用 uk_card_body()。
   title/note 可 NULL。note 显示在卡片右上角（"显示 3 / 6"这类）。 */
lv_obj_t *uk_card(lv_obj_t *parent, const char *title, const char *note);
lv_obj_t *uk_card_body(lv_obj_t *card);      /* flex column，gap UK_S2，flex-grow 1 */
lv_obj_t *uk_card_note(lv_obj_t *card);      /* 右上角说明 label（可 set_text） */
lv_obj_t *uk_card_title(lv_obj_t *card);
/* 卡片在行里的伸缩权重（默认 1）；传 0 = 不抢空间。 */
void uk_card_flex(lv_obj_t *card, int32_t grow);

/* ── 文本 ─────────────────────────────────────────────────────────── */
/* Call after choosing fonts in a bottom-aligned numeric/unit flex row. */
void uk_reading_align_baseline(lv_obj_t *value, lv_obj_t *unit);
/* 常用组合：主文本 / 次文本 / 行标签 / 轴标签 / 数字。 */
lv_obj_t *uk_label(lv_obj_t *parent, const lv_font_t *font, uint32_t hex, const char *txt);
/* printf 风格，自动 lv_label_set_text。格式串交给编译器核（审计 M12）：少写参数、
   类型对不上以前只能等真机上屏幕出乱码/豆腐块。 */
#if defined(__GNUC__)
void uk_set_text(lv_obj_t *label, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#else
void uk_set_text(lv_obj_t *label, const char *fmt, ...);
#endif
/* Numeric labels retain the lv_label API. Explicit opt-in prevents animating IDs/input. */
lv_obj_t *uk_number_label_create(lv_obj_t *parent);
void uk_number_set_text(lv_obj_t *label, const char *text, bool animate);
/* Present value and unit together, including on a closed presentation beat. */
void uk_number_set_reading(lv_obj_t *value, lv_obj_t *unit, const char *text,
                           const char *unit_text, bool animate);
void uk_number_settle(lv_obj_t *label);
void uk_number_motion_enable(bool enabled);
/* Open at most one synchronized numeric/meter batch per configured cadence. */
void uk_number_refresh_begin(void);
bool uk_number_presentation_open(void);
/* Native bar/arc values use UK_METER_SCALE ticks per displayed unit. */
void uk_meter_set(lv_obj_t *obj, int32_t value, bool animate);
void uk_meter_settle(lv_obj_t *obj);
void uk_meter_motion_enable(bool enabled);
int32_t uk_anim_path_damped(const lv_anim_t *a);
#ifdef FNOS_UI_TESTING
void uk_meter_selfcheck(lv_obj_t *parent);
#endif
/* Snapshot/reset-free counters; call only on the LVGL thread while holding its lock. */
typedef struct {
    size_t bytes, peak_bytes;
    uint32_t budget_fallbacks, allocation_fallbacks, mask_fallbacks, animation_fallbacks;
} uk_number_stats_t;
void uk_number_stats(uk_number_stats_t *out);
#ifdef FNOS_UI_TESTING
void uk_number_selfcheck(lv_obj_t *parent);
#endif
void uk_label_ellipsis(lv_obj_t *label);                   /* 超宽省略号（默认不换行） */
lv_obj_t *uk_hairline(lv_obj_t *parent);                   /* 1px 分隔线，撑满宽 */
lv_obj_t *uk_dot(lv_obj_t *parent, uint32_t hex, int32_t d);  /* 状态点（圆形） */

/* ── 清单行（行 = 一个对象：设备/通道/卷/容器） ────────────────────── */
typedef struct {
    lv_obj_t *row;    /* 行容器：flex row，name 段 flex-grow，值段固定 */
    lv_obj_t *name1;  /* 主名（设备名，永不缩写：放不下换行） */
    lv_obj_t *name2;  /* 副名 / 通道名（可省略号） */
    lv_obj_t *val;    /* 数值（num 字体） */
    lv_obj_t *unit;   /* 单位 */
    lv_obj_t *led;    /* 状态点（NULL 表示不带） */
    lv_obj_t *bar;    /* 阈值条（NULL 表示不带） */
} uk_row_t;

/* 建一行。with_led/with_bar 决定行内是否带状态点与阈值条。
   行本身 flex-grow 1（余量长进行高时不压缩内容：内部两侧都居中）。 */
uk_row_t *uk_row_create(lv_obj_t *parent, bool with_led, bool with_bar);
/* 填一行；pct < 0 表示不画条；led_hex = 0 表示点用 UK_OFF。
   animate=false 立即发布全部读数并停止动效；true 仍遵守身份/单位与呈现门规则。 */
void uk_row_set(uk_row_t *r, const char *l1, const char *l2,
                const char *val, const char *unit, int32_t pct, uint32_t led_hex, bool animate);
void uk_row_show(uk_row_t *r, bool show);   /* 显式显示/隐藏（不销毁）；清单适配不靠隐藏尾项。 */

/* ── 自适应池（核心） ─────────────────────────────────────────────── */
/* 池：横向 flex 换行；条目是池的直接子对象。
   条目先全部挂到池上（uk_row_create/uk_pool_add），最后调 uk_pool_relayout()：
   按可用宽度、最小列宽和内容实测宽度决定初始列数；逐次量换行后的行高，
   尝试增加列数使一屏可容纳更多完整行。仍放不下时通过纵向滚动访问全部条目。
   data_fit 为保留兼容的参数，当前不参与裁剪；note_label 非 NULL 时显示 N / N。
   不因设备数量或屏幕高度隐藏清单尾项。 */
void uk_pool_relayout(lv_obj_t *pool, int32_t min_col_w, bool data_fit, lv_obj_t *note_label);
lv_obj_t *uk_pool_create(lv_obj_t *parent, int32_t min_col_w);
void       uk_pool_stretch(lv_obj_t *pool, bool on);   /* 兼容旧调用；当前布局始终使用条目自然高度。 */
void uk_pool_add(lv_obj_t *pool, lv_obj_t *child);
int32_t uk_pool_shown(lv_obj_t *pool);
int32_t uk_pool_cols(lv_obj_t *pool);
/* Initial columns from resolved content widths, before fitting rows to height. */
int32_t uk_pool_width_cols(lv_obj_t *pool);
/* 这个池在 want 行以内会拿到的列数与行宽（want<=0 表示不按行数封顶）。
   预测几何只有这一个入口：调用方别再自己拿池宽和列距算一遍。 */
void uk_pool_measure(lv_obj_t *pool, int32_t want, int32_t *out_cols, int32_t *out_row_w);
/* 预建池已按真实行数定好几何时，同步 uk 的列状态（只记状态，不动布局）。 */
void uk_pool_note_cols(lv_obj_t *pool, int32_t cols);
#ifdef FNOS_UI_TESTING
/* 主机测试用：该池实际跑过几次 uk_pool_relayout。 */
int32_t uk_pool_relayout_count(lv_obj_t *pool);
#endif
/* 视口行对齐：容器纵向溢出时把"半行"赶出视口 —— 只调行距、不动行高、不藏数据
   （容器装得下时行距回到 base_gap）。base_gap = 本来要用的那个行距。 */
void uk_viewport_snap(lv_obj_t *box, int32_t base_gap);

/* ── 清单可读性下限（全页统一） ───────────────────────────────────────
   "清单容器" = 纵向排条目、内容多了自己滚的列表（自适应池、事件列、告警列、
   首页的紧凑对比条）。它承诺至少完整露出**若干整项**：卡片因此不可能被算得
   "比一项还矮"（p1 的三张卡曾按 UK_ROW_H 手算成一行 55px、首页卷池曾手算成 21px）。
   项数只是下限，**高度一律实测**（条目自然高 + 容器行距），不写常数。
   uk_list_readable_min() 就是要用的下限高度（内容本来就不够那么多项时返回内容总高），
   布局拿它当 min_height，preview 的清单可读性审计用同一条式子判违规。

   承诺几项由容器自己带：
   - 池（uk_pool_create）和滚动列（scroll_col）**建出来就是清单**，默认承诺
     UK_LIST_MIN_ROWS 项 —— 新加的列表自动被审计覆盖，不需要记得打标；
   - 条目是可变高复合块（温度页的设备块：展开后一块能比视口还高）或容器本身
     就没有第二项的空间（首页那条紧凑对比条，两行会把磁贴顶高、把上面的卡挤出去）时，
     调用方用 uk_list_mark_one() 把承诺降到一整项。**单项本身就比视口高**时（设备块
     展开态）连"露一整项"都做不到，审计对这种清单免检（它由"能滚 + 文本不被裁"兜底）。 */
#define UK_LIST_FLAG     LV_OBJ_FLAG_USER_3   /* 是清单容器（参与下限审计） */
#define UK_LIST_ONE_FLAG LV_OBJ_FLAG_USER_1   /* 只承诺一整项（默认承诺 UK_LIST_MIN_ROWS 项） */
void    uk_list_mark(lv_obj_t *list);                    /* 承诺 UK_LIST_MIN_ROWS 项 */
void    uk_list_mark_one(lv_obj_t *list);                /* 只承诺一整项（块清单 / 放不下的紧凑条） */
bool    uk_list_is(lv_obj_t *o);
bool    uk_pool_is(lv_obj_t *o);                         /* 池（USER_2） */
int32_t uk_list_promise(lv_obj_t *list);                 /* 该清单承诺几项（1 或 UK_LIST_MIN_ROWS） */
int32_t uk_list_item_max(lv_obj_t *list);                /* 清单里最高的一条（0 = 没有可见条目） */
int32_t uk_list_readable_min(lv_obj_t *list, int32_t items);  /* 完整露出 items 项需要的高 */
int32_t uk_list_content_min(lv_obj_t *list);                  /* 全部条目摊开需要的高 */

/* ── KPI 格（标签 / 大数字 / 单位 / 副读数 / 阈值条） ──────────────── */
typedef struct {
    lv_obj_t *box, *label, *val, *unit, *sub, *bar;
} uk_kpi_t;
uk_kpi_t *uk_kpi_create(lv_obj_t *parent, const char *label);
/* animate 的发布语义与 uk_row_set 相同。 */
void uk_kpi_set(uk_kpi_t *k, const char *val, const char *unit, const char *sub, int32_t pct, bool animate);

/* ── 原生控件的轻封装（自适应尺寸交给 flex，动画交给 LVGL） ───────── */
/* Native line segments on a continuously advancing time axis. Displayed values
   use a trailing mean; raw history stays separate for peaks/counts. */
lv_obj_t *uk_trend_create(lv_obj_t *parent, int32_t points, int32_t series);
lv_chart_series_t *uk_trend_series(lv_obj_t *chart, int32_t idx); /* Display/colour */
lv_chart_series_t *uk_trend_raw_series(lv_obj_t *chart, int32_t idx); /* Read-only statistics */
/* Expand immediately; contract only after a stable 2000 ms target, over 160 ms.
   Range announcement changes emit LV_EVENT_VALUE_CHANGED for card-head notes. */
void uk_trend_set_range(lv_obj_t *chart, int32_t ymin, int32_t ymax);
void uk_trend_get_range(lv_obj_t *chart, int32_t *ymin, int32_t *ymax);
void uk_trend_range_live(lv_obj_t *chart, bool live); /* Stale/unavailable ranges settle. */
/* interval_ms comes from the data producer, not the UI's consumption timing.
   Pass zero for backfill/unknown cadence (establish the window immediately). */
void uk_trend_push(lv_obj_t *chart, int32_t series_idx, int32_t v, uint32_t interval_ms);
void uk_trend_clear(lv_obj_t *chart);  /* Reset both rings and presentation time. */
lv_obj_t *uk_motion_preview_create(lv_obj_t *parent);
void uk_motion_preview_play(lv_obj_t *obj);
void uk_trend_reveal(lv_obj_t *chart);
void uk_trend_settle(lv_obj_t *chart);
/* Page motion (drag/tap/reveal) active: keep real-time travel; optional cap on
   chart repaint (0 = full rate) never above TREND_FPS. */
void uk_trend_set_page_motion(bool active);
void uk_trend_set_gesture_fps(uint32_t fps);   /* bench A/B; 0 = uncapped */
uint32_t uk_trend_gesture_fps(void);
/** 历史曲线启用平滑与流动：只改绘制几何，不动采样数据。 */
void uk_trend_enable_flow(lv_obj_t *chart); /* Snap a history batch/hidden view to newest. */

/* ── 动画（"保证动画效果"：全部走 LVGL 原生 lv_anim） ─────────────── */
/* 只保留真在用的：换页淡入、严重告警呼吸、值条原生补间。
   （`uk_page_load()` 与 `uk_anim_int()` 已删——见 uk.c 里那段说明。） */
void uk_anim_pulse(lv_obj_t *obj, bool on);
/* 淡入：只改 opa，不动坐标，父对象不会裁到它（换页入场用这个）。 */
void uk_anim_fade(lv_obj_t *obj, lv_opa_t from, uint32_t ms, uint32_t delay_ms);
/* 把子树里在飞的 opa 动画立刻落到终值（主机预览截"稳态帧"用；设备上不用调）。 */
void uk_anim_settle(lv_obj_t *root);
/* Draw panel outlines immediately; fill and content follow with a stagger. */
void uk_anim_reveal(lv_obj_t *panel, uint32_t ms, uint32_t delay_ms);
void uk_anim_reveal_settle(lv_obj_t *panel);
/* 值条：原生补间（LV_ANIM_ON），时长取 UK_BAR_ANIM_MS —— 这个值必须在**建条时**
   写进 LV_STYLE_ANIM_DURATION（主题默认 0，不写就是一次到位），见 uk_theme.h。 */
void uk_bar_set(lv_obj_t *bar, int32_t v);

/* ── 阈值配色（唯一来源，供条/点/数字复用） ──────────────────────── */
uint32_t uk_pct_color(float pct);
uint32_t uk_temp_color(float c);

#ifdef __cplusplus
}
#endif
