#pragma once
// 主机预览、测量台架与串口诊断的工装接口：固件业务不调用，所以它不跟界面真身住一间。
// 界面真身（生命周期、翻页、夜间、截图、失败原因）在 fnos_ui.h；这里只有
// "让主机工具/串口读到界面内部几何"的只读探针、自描述与帧表输出。
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "fnos_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 主机侧自描述：把卡片几何吐成 [card] x= y= w= h= 若干行，
   tools/preview/scroll_gap.js 用它当几何唯一来源（别再手抄卡片表）。 */
void fnos_ui_dump_card_map(void);
#ifdef FNOS_UI_TESTING
/* Returns the CPU trajectory tick; off-page updates run at the data cadence. */
uint32_t fnos_ui_readout_trajectory(double *cpu, double *rx, double *tx);
#endif
/* 同上，但写到指定流：预览器在每个快照时把"这一帧"的卡片几何 + 滚动条事实
   （[bar] 行：LVGL 自己算的条子区域与真实滚动余量）追加进一份逐帧表。
   滚动条审计必须按帧取依据 —— 只在建树那一刻取一次，dense/expanded 这些
   真的会溢出的帧就会拿启动态的依据去判（审计 H14）。 */
void fnos_ui_dump_card_map_fp(FILE *fp);

/* 测量台架（CONFIG_FNOS_UI_PERF_BENCH 的合成手势）：**只读**几何探针，屏幕坐标。
   加它们是因为"按下→首帧"必须打在真实控件上，而坐标只有 UI 自己知道；
   要点的导航按钮、要滑的显示区都随分辨率/布局变，脚本里写死坐标等于在测别的东西。
   对象还没建或索引越界时返回 false。特意不返回 lv_obj_t：台架只需要一个能按下去
   的点，拿到对象就会有人在那里改 UI。生产代码不调。 */
bool fnos_ui_nav_center(int idx, int32_t *x, int32_t *y);
bool fnos_ui_swipe_point(int dir, int32_t *x, int32_t *y);

/* 串口 shot 的补充帧表：号码动效的逐帧目标值，只在 numbers 系列截图后打印。 */
void fnos_ui_print_number_shot_times(void);

#ifdef __cplusplus
}
#endif
