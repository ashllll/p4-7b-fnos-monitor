#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "fnos_data.h"     /* fnos_status_t：fnos_ui_link_reason() 要按值看它的 last_err */

// UI 生命周期：
//   * 开机 Preload：用 ui_kit（LVGL 原生 flex）手写六页（JSON 清单 / 代码生成 / MVVM-C 已全部删除）
//   * Open = 原子换页（先隐藏全部旧页并归零偏移，再显示目标页，最后整屏失效）
//   * 可配置 LVGL data tick 拉 fnos_data 快照并刷文案（本文件是唯一的 LVGL 写入者）
//   * set_night 只置标志（esp_timer 任务调用），落地在 LVGL 任务里（线程红线）
//
// 必须在持有显示锁（bsp_display_lock）时调用 fnos_ui_create()。

/* 六页：总览 / 存储 / 网络 / 系统 / 温度 / 告警。配对、设置（原"采集诊断"）与配网
   都是覆盖层，不是页（见 fnos_ui_set_page 注释）。
   改页数时同时核对 fnos_ui.c 的 NAV_TXT、导航图标创建与页面构建分支。 */
#define FNOS_UI_PAGE_COUNT 6

#ifdef __cplusplus
extern "C" {
#endif

void fnos_ui_create(void);        // 幂等：Preload + Open(0)；失败的刷新/手势定时器可重试
// 与 create 同样须持显示锁；仅证明树已建、刷新与手势timer存在，不证明全部构件/实机正常。
bool fnos_ui_ready(void);
// 实际数据帧周期 = max(采集周期, CONFIG_FNOS_UI_REFRESH_MS)；手势动画另走显示帧。
unsigned fnos_ui_refresh_period_ms(void);
// 只在 LVGL 任务且持有显示锁时调用；其他任务使用 fnos_ui_request_page()。
void fnos_ui_set_page(int idx);   // 0..FNOS_UI_PAGE_COUNT-1，越界循环

/* Complete the current transition for deterministic previews / diagnostics. */
void fnos_ui_motion_settle(void);
int  fnos_ui_page(void);
// 三种请求是独立的 latest-value 邮箱，连续投递可合并；不发布其它共享内存。
// page/temp 用原子交换消费，交换之后投递的新请求留待下一次消费；不保证两邮箱联合顺序。
void fnos_ui_set_night(bool on);  // 夜间配色请求（异步落地）
/* 串口 'page n' 用：只置标志，下一跳 ui_tick 里换页（LVGL 只许在 LVGL 任务调）。
   实机验收时人不在板子跟前、又没有触摸自动化，靠它把六页逐页拍下来。 */
void fnos_ui_request_page(int idx);
/* 串口 'temp n' 用：请求展开第 n 台设备的通道网格（只置标志，不负责切页）。
   加它是因为"展开态"必须先点一下才看得到，而实机验收时人不在板子跟前。 */
void fnos_ui_request_temp_expand(int idx);
/* 串口 'shot' 用：让 LVGL 线程把当前页渲染成 512x300 RGB565 快照（2x2 盒式降采样）。
   实机验收要有像素证据，而板上没有快门、macOS 也未必给相机权限——这是本机唯一的
   像素通道。take 自己投递请求、自己等（最多 timeout_ms），成功时 *px 指向常驻快照
   缓冲（RGB565 小端、行优先），下一次请求前一直有效；超时或截不到返回 false、*px
   为 NULL。它能在任意任务里调，但不能在 LVGL 任务里调（快照要等那一帧画完）。 */
typedef enum { FNOS_SHOT_PAGE=1, FNOS_SHOT_CPU, FNOS_SHOT_RX, FNOS_SHOT_TX, FNOS_SHOT_TREND } fnos_shot_t;
bool fnos_ui_shot_take(fnos_shot_t kind, const uint8_t **px, int *w, int *h, uint32_t timeout_ms);
void fnos_ui_print_number_shot_times(void);
/* 串口 'shot pair|detail' 用：0 = 配对卡，1 = 当前页第一行的实体详情。
   这两层覆盖物只能点开，板子上没有触摸自动化——不摊开就永远拍不到它们。 */
void fnos_ui_request_overlay(int kind);

/* 把采集端写在 last_err 里的失败标签翻成用户能照着处理的一句话；不认识的标签返回 NULL。
   它是 refresh() 里那行"为什么连不上"的唯一来源，**公开出来是为了能被断言**：
   主机预览逐个标签核对"翻得出话、且每句都不一样"，否则某个失败场景下那行字会
   整条消失而没人发现。纯函数，不碰任何状态。 */
const char *fnos_ui_link_reason(const fnos_status_t *st);

#ifdef __cplusplus
}
#endif
