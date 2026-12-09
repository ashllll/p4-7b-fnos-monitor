# 两轴评审整改记录（2026-12-09）

基线：`25512f7`（评审固定点）→ `4b195f6`（待评提交）。评审按 `/code-review` 的 Standards 与 Spec 两轴进行；本文记录随后在工作树中的整改、保留边界与验证。

## Standards 轴

| # | 发现 | 处置 | 证据 |
| --- | --- | --- | --- |
| 1 | `docs/verification.md` 仍写主机检查 62 项 | 改为 61 项，与 `tools/host_checks.sh` 的调用数一致 | `docs/verification.md` |
| 2 | 设备验收只有合并结论，缺逐项与证据文件 | 新增 `docs/device-acceptance-2026-12-09.md`：烧录、冷启动、六页物理屏静态项写“通过”，触摸/滑动/动效/自然异常/capture-board 写“未执行” | 同上；原始照片在 `/tmp/board-shots/`，未入库 |
| 3 | `preview.c` 逐行复制 `fnos_pair.c` 的 `pair_step` 与 advice 分派 | 映射收进 `fnos_pair.h` 的 inline `fnos_pair_step_of`/`fnos_pair_step_accepts`/`fnos_pair_advice_for`；预览桩件调用同一份 | `components/fnos_monitor/fnos_pair.h`、`tools/preview/preview.c` |
| 4 | 从用户文案 `strstr` 反推配对恢复建议 | 失败原因改为 `fnos_pair_fault_t`，与 `msg` 并列由调用点显式给出；advice 只按 fault 分派，不再匹配文案 | `fnos_pair.c` 的 `set_view_fault`、`view_project_locked` |
| 5 | 读数环槽与 `s_h_mem/s_h_temp/s_h_ts` 跨文件共享不变量 | `fnos_readout_window_t` 拥有 cpu/mem/rx/tx/temp_max/ts/interval；`fnos_readout_store/seek` 维护槽与游标；`fnos_data.c` 删除旁路数组 | `components/fnos_monitor/fnos_readout.h`、`fnos_data.c` |
| 6 | A01 曾要求每页拆 `ui_page_*.c`，当前 `refresh_p0..p5` 仍在 `fnos_ui.c` | 不采纳文件级拆分：A01 是审计条目而非已接受规则；页面刷新已收成六个页内函数并由 `PAGE_OPS` 选择。继续拆文件需要把大量页面静态状态搬家，当前没有独立头文件的 seam | `fnos_ui.c` 的 `PAGE_OPS` |
| 7 | 页面拆分时部分块落到第 0 列 | 修复 `refresh_p0/p2/p3/p4` 的缩进，闭括号回到函数体层级 | `fnos_ui.c` |
| 8 | 截图等待在 UI 模块内 2 ms `usleep` 忙等 | 新增 `shot_wait_step()`：设备上 `vTaskDelay(1)` 让出 tick，主机上 2 ms `usleep`；不再把 FreeRTOS 拖进主机预览 | `fnos_ui.c` |
| 9 | `test_history_merge.py` 抓源码依赖固定缩进 | 改为按 token 序列空白归一匹配，重排缩进不再破测试 | `tools/test_history_merge.py` |
| 10 | 四个文件缺末尾换行 | 补换行 | `GLOSSARY.md`、`docs/architecture-modules-2026-11-02.md`、`tools/parsecheck/extract.py`、`tools/test_history_merge.py` |

## Spec 轴

| # | 报告项 | 处置 |
| --- | --- | --- |
| 1 | 读数模块应拥有均值、发布、过渡、限速、十进档 | 已把采样去重、5 秒窗口均值、历史环与全部历史字段收进 `fnos_readout.h`；过渡/限速/十进档仍留在 `fnos_ui.c`，因为它们直接消费 LVGL 帧计时与动效偏好。把这条呈现链搬进数据层会把 LVGL 依赖带进模块，属于搬家而不是加深。接口保持 `fnos_readout_accept(status, sample)`，因为去重时钟需要完整状态。 |
| 2 | 预览场景仍是 41 个环境变量 | 入口一次性解析为 `preview_scn_t`；变量名仍是 `run.sh` 与预览进程的外部约定，`run.sh` 用 `env -i` 结构性清场。没有把 41 个名字改成命令行参数，因为那只是换一个同样宽的外部接口，不增加 locality。 |
| 3 | 池应拥有 measure/reflow，UI 仍自己算列宽/行宽 | `uk_pool_measure()` 成为唯一预测入口（纯查询），`uk_pool_measure_changed()` 显式检测列数变化；UI 只保留“待收口”标记并调用共享的 `uk_pool_relayout()`。隐藏 staging 屏保留：实测预建 23 行/122 ms 的收益来自它，重复公式才是要删的缺陷。 |
| 4 | 页面描述表只覆盖 build/refresh | `page_ops_t` 扩为 build/refresh/layout/warm；`page_layout` 与 `pages_warm` 都走表。settle 仍是整屏动效结算，按页拆没有意义，因此不进表。 |
| 5 | data↔net 双向 include | `fnos_net` 暴露链路代次，`fnos_data` 单向 include `fnos_net.h`；网络侧不再 include `fnos_data.h`。 |
| 6 | `uk_number` 被宣称有实例状态，实际是文件级共享 beat | 保留单一 live beat：所有读数在同一拍展示是产品行为，改成 per-label 会让同屏读数分裂。测试通过 `beat_test_begin()` 绑定独立 beat，不再改写生产状态。报告里的“每实例节奏”不采纳。 |
| 7 | 配对阶段模型劈成两半 | `fnos_pair` 直接给出 `step`、`accepts` 与 `fault`；UI 只按 accepts 显隐控件，不再维护平行 `PST_*`；test-only `fnos_pair_last_http_diag` 与 `tools/test_pair_diag.py` 删除；预览不再复制映射。 |
| 8 | 工装 seam 只到 header，dump 函数体仍在 `fnos_ui.c` | `fnos_ui.h` 只留产品接口；主机预览/台架接口进 `fnos_ui_host.h`；截图等预算收成阻塞式 `fnos_ui_shot_take()`。dump 函数留在内部实现旁并在固件编译中裁掉，避免为了 header 洁净把静态状态暴露成新 ABI。 |

### 同批清理

`ui_kit` 中已无调用者的 `uk_grid_*`、`uk_row_show`、`uk_pool_add`、`uk_anim_reveal` 一并删除；相关旧文档保留为历史记录。页面几何缓存与温度网格的失效标记是本轮页面刷新的配套，避免每拍重排整页。

## 验证

- `cmake --build tools/preview/build`：通过。
- `bash tools/preview/run.sh out-final`：`RUN_RC=0`，字形/标签溢出/子对象越界/可点击控件重叠四审计通过。
- 五个配对夹具（state/snapshot/commit/nvs/nvs_transaction）：全部 `RC=0`。
- `python3 tools/test_history.py`、`python3 tools/test_history_merge.py`：`RC=0`。
- `FNOS_IDF_ENV=/tmp/fnos_idf_env.sh bash tools/verify_all.sh --ci`：`VERIFY_RC=0`，60 PASS / 0 FAIL / 4 SKIP（CI 环境豁免）；L2 固件构建与 `tools/stack_check.py` 均通过（日志 `/tmp/verify-final.log`）。
- 最终门禁的 L2 覆盖 `./idf.sh build` 与 `tools/stack_check.py`；若只改主机侧文件，仍以该入口为准。

## 未执行

- 当前工作树尚未重新烧录/重拍物理屏；`docs/device-acceptance-2026-12-09.md` 的实屏证据对应 `4b195f6`，不是本轮整改后的固件。
- 触摸、滑动、动效时序与真实故障注入未由无人在场的代理执行；不冒充通过。
