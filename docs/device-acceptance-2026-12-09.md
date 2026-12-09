# 实机验收记录 2026-12-09

对象：ESP32-P4 7B 开发板，固件来自提交 `4b195f6`（`codex/release-review-fixes`）。取景方式按 [设备验收降级记录](agents/device-acceptance.md)：没有 `capture-board`，用手机光学照片记录物理屏。

| 项目 | 结论 | 证据 / 说明 |
| --- | --- | --- |
| 烧录 | 通过 | `./idf.sh flash`，写 7182736 bytes，Hash of data verified。 |
| 冷启动 | 通过 | POWERON 启动，Wi-Fi 获取 192.168.20.150，`ui created (pages=6)`；50 秒内无 panic、Stack protection、assert 或复位环。 |
| 物理屏静态页面 | 通过 | 01:16–01:20 拍摄六页：首页、存储、网络、系统、温度、告警；文字可读，数据与同版本固件快照一致。 |
| 触摸 | 未执行 | 无人在板前，未拍摄到触摸动作。 |
| 滑动 / 翻页手势 | 未执行 | 串口 `page` 只证明页面控制器，不证明触摸。 |
| 动效切换（完整/精简） | 未执行 | 只能从物理屏设置与诊断卡操作，本次无人操作。 |
| 自然异常状态（stale/denied/error） | 未执行 | 未扰动 NAS、网络、配对或配置。 |
| `capture-board` 1024×600 原分辨率取景 | 未执行 | 本机未安装 `capture-board`；手机照片只证明屏上像素与页面内容。 |

原始照片保存在取证机 `/tmp/board-shots/`（`home0.jpg` 为 4096×3072 首页，`p1.jpg`–`p5.jpg` 为其余页面，`pages-photo.jpg` 为 3×2 拼图），未纳入仓库。手机为安卓机，经 ADB 控制相机拍摄。
