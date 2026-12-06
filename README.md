<p align="center">
  <img src="assets/readme/hero.svg" width="100%" alt="fnOS Monitor — 飞牛 NAS 的桌面状态屏；负载、流量、容量与温度，一眼可见。">
</p>

# fnOS Monitor

**飞牛 NAS 的桌面状态屏。** ESP32-P4 · 7 英寸触控 · 1024 × 600 · 原生 LVGL

[快速开始](#快速开始) · [六页界面](#界面预览) · [读数与动效](#读数与动效) · [架构与数据流](#架构与数据流) · [硬件要求](#硬件要求) · [文档导航](#文档导航)

[![CI](https://github.com/ashllll/p4-7b-fnos-monitor/actions/workflows/ci.yml/badge.svg)](https://github.com/ashllll/p4-7b-fnos-monitor/actions/workflows/ci.yml)
[![最新固件](https://img.shields.io/github/v/release/ashllll/p4-7b-fnos-monitor?label=%E5%9B%BA%E4%BB%B6)](https://github.com/ashllll/p4-7b-fnos-monitor/releases/latest)

![fnOS Monitor 总览：CPU、内存、设备状态、网络、存储容量与最热温度](docs/images/ui-michka-slate-2026-10-22/overview.png)

一个独立屏幕，持续呈现 NAS 的运行状态。日常看仪表、趋势和状态；需要深入时，再进入存储、网络、系统、温度与告警页面。fnOS 配套应用负责采集，开发板负责显示。

> 画面由源码通过真实 LVGL 在主机渲染，使用匿名夹具与合成读数；不是个人 NAS 快照或物理屏幕照片。这 15 个文件于 2026-11-02 用源码基线 `6ae531d` 渲染，可用于版面参考；此后读数动效（ADR-0014～0017）、温度分组与配网清单有更新，像素细节以当前构建为准。[查看全部界面文件与复现说明](docs/images/ui-michka-slate-2026-10-22/README.md)。主题与布局见[石板灰界面记录](docs/ui-michka-slate-2026-10-22.md)。

## 当前发布：v1.1.3

2026-12-06 发布，构建自 `main` 合并提交 `2b18ebd`，全量门禁 **61 PASS / 0 FAIL / 4 SKIP**。固件用 `vX.Y.Z` 标签发布；NAS 配套应用走自己的 FPK 版本号（当前 1.2.11）。

| 用途 | 下载 |
| --- | --- |
| 完整烧录包（推荐） | [fnos-monitor-v1.1.3-full.zip](https://github.com/ashllll/p4-7b-fnos-monitor/releases/download/v1.1.3/fnos-monitor-v1.1.3-full.zip)：含应用、bootloader、分区表、`flash_args` 与 `FLASH.txt` |
| 仅应用镜像 | [fnos_monitor.bin](https://github.com/ashllll/p4-7b-fnos-monitor/releases/download/v1.1.3/fnos_monitor.bin)（7,182,192 字节）；另有 `fnos_monitor.elf`、`.map`、`flasher_args.json` |

本次发布的内容：

- **读数按合同动效**：CPU 与主网口改为滑动均值逐帧过渡，上下行与合计统一走十进限速，KB 档取整（ADR-0014～0017）。
- **上传与下行一致**：上行不再逐样本瞬跳，与下行共享 1.2／12／120 KB/s 的十进限速档；合计始终等于屏上所见的上下行之和。
- **发布审计收口**：NAS 令牌只走请求头、错误文案脱敏、负温与 0 °C 保留、契约正则收紧；FPK 1.2.11 重新打包并与源码逐文件一致。
- **固件健壮性**：配网凭据先验证后发布、扫描 20 秒超时兜底、配对 NVS 写在锁外、历史回填 1 s→60 s 指数退避。
- **界面细节**：温度分组每帧只算一次并对溢出行数给出计数提示；配网 AP 清单按实际数量建行并显示总数（含「共 N 个，上下滑动看全」）。

升级到本版前：配对凭据与证书保存在 NVS（0x9000 起的分区），只刷应用、bootloader 与分区表不会清空；执行整片擦除会丢失配对，需要重新走一次配对码流程。

## 一眼掌握，按需深入

- **读数与趋势**：CPU、内存、容量、流量与温度集中呈现；网速双线趋势位于网络页。
- **动效可读**：常规读数在约 480 ms 内匀速走到新值，变化不足一个半末位刻度时 80 ms 内落定；短脉冲会被五秒时间加权均值摊开，不会一闪而过。
- **清单随设备变化**：卷、阵列、磁盘、网口、容器、温度通道与 Wi-Fi 热点按实际数据创建，长名称与长清单可换行、滚动查看。
- **数据状态清楚表达**：实时、旧值、无数据、权限不足与离线分别提示；保留真实零值，缺失不会伪装成健康。
- **屏幕完成配置**：Wi-Fi、HTTPS 配对与证书指纹核对无需写入 NAS 管理员密码；详情保留打开时的快照。

底部导航直达六页，横向拖动以原生裁剪揭示下一页，内容保持原位、边界跟随手指；清单纵向滚动，布局时把卡底对齐到整行，展开的设备块可能高于视口。当前默认 `michka` 主题复刻 [michka](https://michka.org/) 的 slate sensor-panel 皮肤：近黑画布、灰色纯色气泡卡片、居中的方块帽标题、Inter 数字。夜间按配置时段自动压暗配色与背光，亮度与时段在编译配置中设定，屏幕内只提供动效开关。

## 硬件要求

| 部分 | 当前目标 |
| --- | --- |
| 开发板 | Waveshare ESP32-P4-WIFI6-Touch-LCD-7B |
| 屏幕 / 触摸 | 7 英寸，1024×600 MIPI-DSI，EK79007 / GT911 |
| 无线连接 | 板载 ESP32-C6，通过 ESP-Hosted SDIO |
| 固件工具链 | ESP-IDF 5.5.5，LVGL 9.6.0 / adapter 0.7.3，目标 `esp32p4`，默认 P4 rev3.x |
| NAS 端 | fnOS、`python312`；当前配套安装包声明 `platform=x86` |
| 网络 | 开发板可访问 NAS 的 HTTPS 遥测端口，应用默认 `8798` |

当前只迭代这块开发板的横屏。设备数量、名称与清单布局按实际数据自适应；其他分辨率和竖屏不属于当前支持范围。本仓库默认按 ESP32-P4 rev3.x 构建（`CONFIG_ESP32P4_REV_MIN_300`）；pre-v3 板卡需改用对应的芯片版本选项。

## 快速开始

### 首次使用流程

以下按默认 HTTPS 模式展示。先准备 NAS 应用和开发板，再在屏幕上完成配对；证书指纹需要人工对照 NAS 管理页。

![首次配对流程：准备两端、核对指纹、确认配对结果与失败出口](assets/readme/first-connection.gif)

动图按屏幕顺序播一次完整配对；静态矢量源见 [first-connection.svg](docs/diagrams/first-connection.svg)。

配对码过期时在管理页重新生成；网络、证书或保存失败时按屏幕提示处理。只有显示「配对完成」后才进入日常监控。

### 1. 在 fnOS 安装配套应用

1. 在应用中心安装依赖 `python312`。
2. 下载 [飞牛监控安装包](nas/fpk/nasscreencompanion.fpk)，通过「应用中心 → 手动安装」安装。
3. 保持默认 HTTPS 与配对令牌，确认遥测端口（默认 `8798`）。需要容器状态时启用容器采集。
4. 从飞牛桌面打开「飞牛监控」，在「能力矩阵」检查当前设备能采集哪些数据，同页「诊断」可看逐项原始读取结果。

<!-- fpk-metadata:start -->
仓库当前安装包版本 **1.2.11**，大小 **109293 字节**，SHA-256：

```text
392582555e648f029eb4e2cb0a7f439a1a79614ae1b8dda4e04b14fe31f6283f
```
<!-- fpk-metadata:end -->

该哈希用于核对当前下载文件；历史实机升级与性能记录有各自的产物基线，见[版本与验证边界](#最近迭代与版本边界)。安装、升级、TLS、权限与端口排障见 [飞牛应用说明](nas/fpk/README.md)。

### 2. 烧录开发板固件

**方式一：直接使用发布包。** 解压 `fnos-monitor-v1.1.3-full.zip`，按包内 `FLASH.txt` 烧录；`flash_args` 已写明 0x2000 bootloader、0x8000 分区表、0x10000 应用：

```bash
esptool.py --chip esp32p4 -p /dev/cu.YOUR_BOARD_PORT -b 460800 write_flash @flash_args
```

`@` 只接受文本参数，不要对它使用 `flasher_args.json`；不要执行 `erase_flash`。

**方式二：从源码构建。** 先激活 ESP-IDF 5.5.5 环境及其配套工具链，使 `IDF_PATH`、Python 和 RISC-V 编译器可用，再执行：

```bash
git clone https://github.com/ashllll/p4-7b-fnos-monitor.git
cd p4-7b-fnos-monitor
cp components/fnos_monitor/fnos_config.example.h components/fnos_monitor/fnos_config.h
./idf.sh build
```

模板可直接构建。真实参数可保存在被忽略的 `fnos_config.h`，也可通过屏幕配置；无需把个人凭据提交到仓库。已有 `sdkconfig` 不会自动被新默认值覆盖；当前 `sdkconfig.defaults` 默认主题为 `michka`。从旧配置升级并切换到当前主题时，在 menuconfig 的 fnOS monitor 主题项选择 `michka`，更新设置前先备份；依赖版本见 [dependencies.lock](dependencies.lock)。

识别开发板串口，替换示例路径后烧录：

```bash
export FNOS_SERIAL_PORT='/dev/cu.YOUR_BOARD_PORT'
./idf.sh -p "$FNOS_SERIAL_PORT" -b 230400 flash
./idf.sh -p "$FNOS_SERIAL_PORT" monitor
```

`idf.sh` 支持 `FNOS_IDF_ENV=/path/to/activation.sh ./idf.sh build`。源码与配置模板随仓库分发，个人实机固件和 NVS 留在本地。

联网后可在串口输入 `wifi version`，通过官方 RPC 只读查询板上无线协处理器的固件版本。它与 `dependencies.lock` 中的主机 ESP-Hosted 依赖版本分别记录；离线或查询失败会提示原因，不执行协处理器升级。该查询在实机上曾超时返回 `ESP_FAIL`（官方 `Req[0x15e]`），当前 C6 版本仍未取到；它是兼容性调查入口，不代表已可读取版本。

### 3. 连 Wi-Fi 并建立设备信任

1. 在开发板 Wi-Fi 面板扫描并连接无线网络。
2. 在 NAS 管理页「设备配对」生成六位配对码。
3. 在屏幕填写 NAS 地址、应用实际遥测端口及配对码。
4. 对照 NAS 管理页，逐段核对开发板显示的证书 SHA-256 指纹，一致后接受配对。
5. 回到总览，检查数据新鲜度和各采集来源状态。

应用默认端口是 `8798`；模板中的 `8799` 是独立采集器（SSH + systemd）的默认端口，保存后的配对端点覆盖模板。换证书需要重新确认信任，撤销设备后该设备的遥测请求被拒绝。首次明文引导只提供公开证书，不能代替指纹核对。

## 界面预览

总览主图展示日常最常看的指标。其余页面各自回答一个问题：

| 页面 | 关注什么 |
| --- | --- |
| 存储 | 容量还够吗？卷、阵列、磁盘的健康与读写如何？ |
| 网络 | 当前收发多快？近期吞吐是否波动？各接口是否在线？ |
| 系统 | 容器是否运行？系统摘要与硬件状态如何？ |
| 温度 | 哪个设备最热？展开设备查看完整温度通道。 |
| 告警 | 哪些事件需要先处理？无告警时继续查看采集体检。 |

### 存储：容量与阵列健康

![存储界面：容量摘要、存储卷与阵列健康](docs/images/ui-michka-slate-2026-10-22/storage.png)

<details>
<summary><strong>展开网络、系统、温度与告警界面</strong></summary>

### 网络：收发速率、双线趋势与接口状态

![网络：收发速率、双线趋势与接口状态](docs/images/ui-michka-slate-2026-10-22/network.png)

网络页主读数与总览共用同一套读数时钟：上行、下行各自按当前读数选择单位，限制档按十进量级切换；双线趋势画原始历史，量程与峰值不受显示限速影响。

### 系统：容器、硬件温度与摘要

![系统：容器、硬件温度与摘要](docs/images/ui-michka-slate-2026-10-22/system.png)

### 温度：最高温与设备通道

![温度页：全宽最热摘要与按设备的通道清单](docs/images/ui-michka-slate-2026-10-22/temperature.png)

当前温度页只保留全宽最热摘要与按设备的通道清单，不再有趋势卡，见[布局与验证](docs/ui-temperature-compact-2026-10-24.md)。设备块与通道行按实际数据建行；每帧只计算一次分组，清单超出预算时以「界面内存不足 · N 台温度设备未显示」明说，不静默丢设备。

### 告警：按严重程度筛选事件

![告警：按严重程度筛选事件](docs/images/ui-michka-slate-2026-10-22/alerts.png)

</details>

<details>
<summary><strong>展开配网、配对、详情与夜间模式</strong></summary>

### 从连接到查看详情

配网、配对和诊断沿用主界面的控件语言。Wi-Fi、六位配对码与设备证书指纹可在屏幕上配置；NAS 地址与端口在配对中获取，未配对时回落到固件配置的模板端点。Wi-Fi 扫描结果按真实热点数建行，卡头显示总数与「上下滑动看全」，超过一屏也能翻到最后一条。

| 选择 Wi-Fi | 输入网络口令 |
| --- | --- |
| ![Wi-Fi 扫描：通用演示网络与信号状态](docs/images/ui-michka-slate-2026-10-22/wifi-scan.png) | ![Wi-Fi 输入界面与屏上键盘](docs/images/ui-michka-slate-2026-10-22/wifi-keyboard.png) |

| 输入六位配对码 | 核对 NAS 证书指纹 |
| --- | --- |
| ![NAS 配对码输入与三步指引](docs/images/ui-michka-slate-2026-10-22/pairing.png) | ![证书指纹确认界面，使用固定测试指纹](docs/images/ui-michka-slate-2026-10-22/pairing-certificate.png) |

| 存储卷详情 | 容器详情 |
| --- | --- |
| ![只读存储卷详情](docs/images/ui-michka-slate-2026-10-22/volume-detail.png) | ![只读容器资源详情](docs/images/ui-michka-slate-2026-10-22/container-detail.png) |

详情保留**打开时的快照**，方便稳定阅读。列表刷新或设备改名不会悄悄更换正在查看的对象。

<details>
<summary><strong>设置与采集诊断</strong></summary>

![设置与诊断：连接、采集和运行信息](docs/images/ui-michka-slate-2026-10-22/diagnostics.png)

诊断页按「连接 / 采集 / 运行」分组，共 11 行；截图可见前 9 行，运行组的「采集段」与「动效」需滚动查看。连接失败时可查看连接结果、最近错误、数据年龄与采集段状态；配网、配对入口集中在同一面板。诊断保留原始采样值，不套显示限速。

</details>

| 告警无事件态（含体检摘要） | 夜间模式 |
| --- | --- |
| ![告警页无事件态：严重程度筛选与 2×2 体检摘要](docs/images/ui-michka-slate-2026-10-22/health-summary.png) | ![夜间总览](docs/images/ui-michka-slate-2026-10-22/night.png) |

`health-summary.png` 与上方告警图为同一帧的无事件状态。无告警事件不等于所有指标都正常，体检块会继续回答「看住了什么、现在什么状态」。夜间配色可直接看到，背光压暗需在真实屏幕上体验。

</details>

## 两端如何连接

### 日常数据流

箭头表示数据或请求的方向。屏幕主动拉取遥测；虚线区分可选容器数据与遥测响应。

![日常数据流：NAS 采集、可选 Docker、管理网关、开发板 HTTPS 拉取与 LVGL 快照显示](assets/readme/runtime-data-flow.gif)

动图从采集逐段点亮到界面显示；静态矢量源见 [runtime-data-flow.svg](docs/diagrams/runtime-data-flow.svg)。

两张图按当前实现重绘，沿用项目仪表视觉；动图由 SVG 与 motion spec 渲染，[源文件与复现命令](docs/diagrams/README.md)随仓库保留。

管理页通过飞牛应用网关打开。遥测通路随部署形态不同：飞牛伴生应用默认 `8798`（HTTPS + 配对令牌），独立采集器默认 `8799`（HTTP + 令牌），配对成功后以 NVS 中的端点为准。遥测请求由 `fnos_poll` 任务发出；配对阶段的取证书、TLS 探针与配对请求在独立的 `fnos_pair` 任务里，两者都不在 UI 任务中执行。UI 只读取内存快照；请求或解析失败保留最后有效数据，并提示连接／新鲜度状态。采集使用 Linux 本机来源；当前实现没有调用飞牛私有遥测 API。

| 数据 | 来源与条件 |
| --- | --- |
| CPU、负载、内存 | `/proc/stat`、`/proc/loadavg`、`/proc/meminfo` |
| 网络接口与速率 | `/proc/net/dev`、默认路由；各接口独立计算 |
| 存储、阵列、磁盘 IO | `/proc/mounts`、`statvfs`、`/proc/mdstat`、`/proc/diskstats` |
| ZFS 缓存 | 有 ZFS 时读 `/proc/spl/kstat/zfs/arcstats`（ARC 容量与命中率，不可读时显示「未采集到 ZFS 数据」） |
| 硬件温度 | `/sys/class/hwmon/*/temp*_input`；FPK 另对无 hwmon 的 MPT 控制器使用固定只读 IO Unit page 7 请求，依驱动和可读通道 |
| 容器与资源 | 显式启用后，由受限辅助进程查询固定 Docker GET |
| 可选 SMART | `smartctl -j -H -n standby,3`；依工具、设备、权限与启用选项 |

管理服务以普通包用户运行；生命周期脚本与独立 Docker／MPT 只读辅助进程使用各自所需权限。磁盘和网口清单可能包含逻辑／虚拟设备，条目数量不能直接当成物理数量。字段语义见 [遥测说明](docs/ui-telemetry-2026-10-12.md)。

## 架构与数据流

### 固件：一条快照，多个执行体

`main/main.cpp` 依次完成：NVS 初始化 → Wi-Fi 起站（数据层等联网，UI 不等）→ MIPI-DSI 显示与触摸 → 主题定色 → `fnos_ui_create()` 建六页构件 → `fnos_data_start()` 起轮询 → 夜间背光定时器 →（可选）长测心跳。显示起不来时只剩串口 CLI：`ui_retry_task` 按 5/10/20/40/60 秒最多重建 5 轮，这段时间不采集数据。

| 执行体 | 职责 | 边界 |
| --- | --- | --- |
| LVGL 任务（12 KiB 栈，置于 PSRAM） | `fnos_ui.c` + `ui_kit` 的全部写屏；面板刷新周期 15 ms，数据帧最小间隔 100 ms；六页常驻，tick 只刷当前页正文，其余页记 dirty | 只调纯内存读接口（`fnos_data_get`、`fnos_net_rssi`）；扫描只投递 `fnos_net_scan_request()`，绝不同步等 RPC |
| `fnos_poll`（6 KiB 栈） | 唯一发遥测 HTTP 的任务：超时、退避、断线判定、提交快照、写曲线环；默认 200 ms 一拍，运行时可 `poll <ms>` 覆盖 | 唯一写快照的任务，写时持锁 |
| `fnos_pair`（7 KiB 栈） | `GET /api/v1/identity` 取证书、TLS 探针、`POST /api/v1/pair` | 信任建立独立于轮询；成功后写 NVS 并递增代次，轮询侧重建端点 |
| Wi-Fi 事件任务与 `wifi_cli` | 事件回调只置标志位；重连、起站重试、扫描超时等 ESP-Hosted 同步 RPC 全在 `fnos_net_service()` 里执行 | UI 与事件回调都不进入 RPC；扫描 20 秒无 `SCAN_DONE` 自动解除忙态并报失败 |

### 固件侧数据边界

- 一份快照：`fnos_status_t` 常驻 PSRAM，互斥量保护；读侧非阻塞，拿不到锁就沿用上一帧数值与有效性，不把整屏刷成「--」。
- 清单与字符串是引用计数的借用存储，跨刷新保留必须 `fnos_status_copy`、结束用 `fnos_status_release`，禁止裸结构体复制。
- 超预算（整帧 256 KiB、快照 1 MiB）时置 `source_dropped` 并在屏上提示，不静默少显示。
- 曲线环与快照分离：源模块 `status != "ok"` 时写入缺口，而不是补 0。
- 历史回填失败按 1 s → 2 s → … → 60 s 指数退避并停在上限；恢复有效、序号重启或时钟回退时重新初始化，重复的源序号／毫秒戳只更新连接与耗时。

<details>
<summary><strong>固件模块职责与遥测接口清单</strong></summary>

模块：

- `fnos_ui.c` + `ui_kit/`：六页（总览／存储／网络／系统／温度／告警）与全部控件、主题、动效。
- `fnos_data.c`：轮询、快照提交、曲线环、诊断计数、历史回填退避。
- `fnos_net.c`：Wi-Fi STA、C6 RPC 调度、扫描缓存与超时兜底、RSSI（5 秒 TTL）。
- `fnos_pair.c`：TOFU 配对状态机与 NVS 持久化（落盘在状态锁外，带取消检查）。
- `fnos_snapshot.c`：JSON → `fnos_status_t`，预算与引用计数；平台无关，主机预览用同一份。
- `fnos_perf.c` / `fnos_perf_display.c`：台架性能计数，未启用 `CONFIG_FNOS_UI_PERF_BENCH` 时不参与编译。
- `fnos_wifi_cli.c` / `fnos_wifi_store.c`：串口 CLI 与凭据存储。

遥测面（伴生应用默认 8798）：

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/api/v1/health`、`/healthz` | 存活与 `ready` |
| GET | `/api/v1/identity` | 鉴权之前可取，返回协议版本、主机、TLS 状态与 `cert_pem`；明文连接只放行这一条 |
| POST | `/api/v1/pair` | 配对；每 IP 5 次 / 300 秒限流 |
| GET | `/api/v1/status` | 遥测快照；明文连接被引导拦截（403），TLS 连接缺令牌返回 401 |
| GET | `/api/v1/history?n=` | 曲线回填，列为 `ts,cpu,mem,rx_kbs,tx_kbs,temp_max` |

管理端点（`/`、`/api/state`、`/api/probe`、`/api/diagnostics`、`/api/logs`、`/api/status-now`）只在 Unix Socket 上响应，并要求网关身份头。设备令牌只从 `X-Token` 请求头读取，不接受查询串回退。

</details>

### NAS 侧：一个进程、两个对外面

- 管理面：Unix Socket `app.sock`（0600），飞牛网关校验登录态后转发并带 `X-Trim-Userid/Isadmin/Username`，前缀 `/app/nasscreencompanion`。信任建立在安装用户与目录权限上，不抵御同 UID 进程伪造。
- 遥测面：TCP `8798`，默认 TLS + 配对令牌，严格只读，不含任何管理动作。
- 模块：`nas_companion_server.py`（路由、鉴权、限流、静态管理页）、`fnos_collector.py`（`/proc`、`/sys`、`statvfs`、`mdstat`、`diskstats`、hwmon、SMART、ZFS ARC）、`docker_api.py`（经继承 FD 的只读 Docker 传输）、`telemetry_snapshot.py`（每拍一次编码）、`cmd/docker_launch.py`（root 生命周期：先读 Docker／MPT，再降权起服务）。
- `nas/fnos-agent.py` 是并存的独立采集器（SSH + systemd，默认 HTTP `8799`），与伴生应用互不接管；端口被占时只报错退出。

### 一次遥测请求的链路

1. NAS 的采样线程按 `interval`（默认 1.0 秒）采样，生成候选后深拷贝并一次性编码为 JSON（`allow_nan=False`）；HTTP 层只读这份已发布字节，不再触碰采集对象。
2. 板端 `fnos_poll`：先 `fnos_net_service()`，离线则只标记状态；在线则发 `GET https://<nas>:8798/api/v1/status`，带 `X-Token`，超时 3 秒，keep-alive。
3. 服务端校验令牌后返回预编码 body，只在尾部拼上本次请求的 `age_s`／`app`／`app_ver`。
4. 板端解析进 `fnos_status_t`，持锁提交：浅拷贝 + 序号递增 + 写曲线环。
5. UI 在下一个 tick 取这份快照渲染；顶栏与底栏每 tick 更新，正文只刷当前页。
6. 失败路径：连续 3 拍才判离线，退避每次 +1 秒、封顶 5 秒；屏上保留旧值并给出 Wi-Fi／域名／TLS／令牌／解析／预算对应的中文原因。

## 读数与动效

CPU 与主网口（上行、下行、合计）的屏上读数按 [ADR-0014](docs/adr/0014-telemetry-linear-counter.md)～[ADR-0017](docs/adr/0017-tx-slew-and-integer-kb.md) 的合同呈现：

| 规则 | 行为 |
| --- | --- |
| 过渡 | 读数从当前可见值匀速走到新目标，常规最多 480 ms，变化不足一个半末位刻度时 80 ms 落定；动效在 32 ms 计时器上推进，图表与卡片同一进度 |
| 均值 | 每个有效样本更新最近五秒的时间加权平均：权重 = 样本覆盖区间与窗口重叠毫秒 ÷ 5000，总和为 1；一次 200 ms 的脉冲只占 4% |
| 限速 | CPU 每秒最多 0.6 个百分点；上下行按十进量级 1.2／12／120 KB/s，升档到阈值、降档低于 90%；合计等于屏上所示上下行之和 |
| 单位与精度 | 按当前读数选 KB/s、MB/s、GB/s；KB 档 ≥10 显示整数，<10 一位小数；MB/s 与 GB/s 1–10 两位小数、10 以上一位小数，四位数取整 |
| 不套限速的部分 | 图表量程、峰值、诊断明细与原始历史；磁盘行跟各盘原始读写速率插值，不跨盘延续 |

ADR-0017 的试验项「把过渡下限抬到 1000 ms」被主机回归否决并回退：慢爬升每次重新定时都会多等一秒，破坏连续到达时刻。限速带先封顶冲刺速度，已经足够压住摆动。取舍见该 ADR 末段。

## 硬件自适应与资源边界

卷、阵列、磁盘、网口、容器、温度通道与配网热点按实际清单分配，长名称保留，长清单可滚动。超预算或解析失败会明确报错并保留最后有效快照，避免把缺失数据当成健康零值。

<details>
<summary><strong>配置与资源预算</strong></summary>

| 配置 | 默认 | 含义 |
| --- | ---: | --- |
| `CONFIG_FNOS_STATUS_MAX_BYTES` | 262144 B | 遥测整帧字节预算 |
| `CONFIG_FNOS_SNAPSHOT_MAX_BYTES` | 1048576 B | 单份清单与字符串存储预算 |
| `CONFIG_FNOS_UI_LIST_MIN_WIDTH` | 260 px | 首选清单宽度，实际列数由空间与文本推导 |
| `CONFIG_FNOS_UI_NUMBER_BUDGET_BYTES` | 131072 B | 数字动效字形的临时层预算；耗尽时回落到最新静态读数，不影响遥测与清单 |
| `CONFIG_FNOS_UI_TEXT_SCRATCH_BYTES` | 256 B | 栈上文本格式化暂存；更长文本改用等长分配，不截断 |
| `CONFIG_FNOS_UI_REFRESH_MS` | 100 ms | 数据帧最小间隔；读数动效在移动期间缩到 32 ms |
| `CONFIG_FNOS_POLL_INTERVAL_MS` | 200 ms | 遥测请求周期，运行时可用 `poll <ms>` 覆盖 |
| `CONFIG_FNOS_UI_REDUCED_MOTION` | 关闭 | 保留跟手，松手直接落定 |
| `CONFIG_FNOS_PALETTE` | `michka` | 当前 slate sensor-panel 主题；历史主题仍可选择 |
| `CONFIG_FNOS_SOAK_DIAG` | 关闭 | 72 小时长测心跳（每 10 秒一行 `FNOS_DIAG` JSON），生产版保持关闭 |

预算限制字节资源，不限定设备数量。受控 UI 分配失败有提示与回列表重试；真实 LVGL 内存耗尽恢复仍是开放验收项。[硬件自适应记录](docs/ui-hardware-adaptive-audit-2026-10-08.md)包含清单、名称与滚动验证范围。

</details>

## 开发与验证

主机预览编译同一份 `fnos_ui.c`、`ui_kit`、生成字库及 LVGL，板级接口使用测试替身。改完先跑统一入口：

```bash
# 四级证据：L1 主机回归 + L2 构建/栈深 + 可选 L3 实机与拍屏
bash tools/verify_all.sh                          # 加 --flash --port /dev/cu.xxx、--photo
```

也可以拆开跑：

```bash
./idf.sh build
bash tools/preview/run.sh
python3 tools/stack_check.py
python3 tools/test_history_merge.py
```

`tools/host_checks.sh` 是与发布报告共用的主机检查清单（当前 62 项）：字段契约、证书指纹三方一致、管理页接口字段、六段采集截断、满载 JSON 解析、配网提交代次与迟到事件、触摸探测三次重试与无触摸降级、配对状态边界、历史合并、完整主机预览（字形／格式残留／标签溢出／子对象越界／触控压叠／对比度审计）以及 FPK 打包与源码一致性。`tools/verify_all.sh` 逐项执行它，再补固件构建与静态栈深；CI 里最终记 **61 PASS / 4 SKIP**，豁免项来自 [`tools/ci_host_skip.txt`](tools/ci_host_skip.txt)（例如板子模拟器需要真实主机/端口）。

### 持续集成与发布

每次推送到 `main` 或开 PR，GitHub Actions 用 `espressif/idf:v5.5.5` 容器跑一遍 [.github/workflows/ci.yml](.github/workflows/ci.yml)：先 `bash idf.sh build`（主机预览要读生成的 `build/config/sdkconfig.h`），再 `bash tools/verify_all.sh --ci` 走完 L1 主机回归、L2 构建与静态栈深、`ui_kit` 出局检查；证据目录与固件二进制作为 artifact 保留 14 天。`main` 的合并检查即 `build + host checks`。

推 `v*` 标签时，同一份构建产物发布为 GitHub Release（当前为 [v1.1.3](https://github.com/ashllll/p4-7b-fnos-monitor/releases/tag/v1.1.3)）：完整包 zip（解压后按包内 `FLASH.txt` 用 `@flash_args` 烧录），以及 raw 固件 bin、bootloader、分区表、elf、map、`flasher_args.json` 与 `FLASH.txt`。

本地提交与推送使用全局 Git hooks（`core.hooksPath=/Users/llll/.config/git/hooks`）：提交时运行 `bash scripts/preflight.sh --staged`，推送时运行 `bash scripts/preflight.sh`。本地检查通过后再推送；现有 Actions 工作流继续执行构建与主机回归，合并前确认检查通过。

`.fpk` 不在 CI 里产出：托管 runner 上没有 `fnpack`，应用仍按[飞牛应用说明](nas/fpk/README.md)在本地 `bash nas/fpk/build.sh` 打包，包内 app 与源码一致性由 `verify_package_sources.py` 当场核对。

2026-10-23 的完整预览记录生成 **131 张 1024×600 状态 PNG + 10 张刷新／对齐回归 PNG**，并执行字形、格式残留、标签溢出、对象越界、触控重叠与对比度审计，覆盖不同硬件组合和受控分配失败。这个数量对应[当日验证记录](docs/ui-validation-2026-10-23.md)，不是未来运行固定不变的样本总数。数字、仪表及切页动效的独立入口见[预览说明](tools/preview/README.md)。本页产品图的文件映射与校验值见[图片清单](docs/images/ui-michka-slate-2026-10-22/manifest.json)。

固件构建和主机渲染不代替实机验收。[2026-10-24 裁剪揭示对照](docs/ui-drag-lvgl96-2026-10-24.md)中，三页在线拖动 P50 帧间隔从约 38–48 ms 降到约 16.56 ms，接近面板 60 Hz；P95 仍约 28–37 ms，未达到全程锁定 60 FPS。实拍仍受斜拍与局部遮挡限制，完整触控验收仍开放。此前结果见 [2026-10-23 验证记录](docs/ui-validation-2026-10-23.md)；当前实施待办集中见[待办与验收缺口](docs/todo-implementation-2026-10-23.md)。没有 `capture-board` 时按[设备验收降级记录](docs/agents/device-acceptance.md)执行：手机光学录像可证明真实像素与屏上可见的数字变化，固件 `shot` 与串口 `page` 都不能替代物理屏与触摸结论。

<details>
<summary><strong>最近迭代与版本边界</strong></summary>

### 最近迭代与版本边界

- **当前发布基线 `2b18ebd` / v1.1.3（2026-12-06）**：读数按 ADR-0014～0017 收口——五秒时间加权均值、480 ms 线性过渡、CPU 0.6 个百分点／秒与上下行 1.2／12／120 KB/s 十进限速、KB 档取整，合计等于所示上下行之和；发布审计剩余 12 项闭环（NAS 令牌只走请求头、错误文案脱敏、负温与 0 °C、契约正则；固件配网先验后发布、扫描 20 秒兜底、配对落盘出锁、回填 1 s→60 s 退避；UI 温度分组缓存与未显示计数、AP 清单自适应）。全量门禁 61 PASS；手机录像取证数字行带大跳变帧 162→25/297（8.4%），`capture-board` 实屏像素与真实触摸仍未执行。FPK 1.2.11 重新打包为 109293 B 并与源码逐文件一致，真实 NAS 升级仍未做。
- **此前发布基线 `6ae531d`（2026-10-30）**：审计项收口与 FPK 1.2.11——汇聚负载单次采样、ZFS 与卷容量语义、Docker JSON 与超时、触摸探测失败后无触摸启动、网卡失联重关联，默认主题定为 `michka`。打包流程新增「包内 app 与源码逐文件一致」门禁。
- **此前已发布基线 `b64be21`（2026-10-23）**：完成圆环与同行单位对齐、Wi-Fi 恢复及网络清单布局缓存，源码已发布。在线拖动实测仍约 20–26 FPS；手势、整屏实拍、长期运行与故障恢复边界见[验证记录](docs/ui-validation-2026-10-23.md)和[当前待办](docs/todo-implementation-2026-10-23.md)。
- **michka 石板灰界面（2026-10-22 视觉基线）**：六页共用一套 slate sensor-panel 皮肤——近黑画布、灰色纯色气泡卡片、居中方块帽标题、Inter 数字、顶栏日期与大号时钟；清单统一行高，卡底只停在整行；图表去掉刻度只留卡头量程。2026-10-25 起卡片统一为纯色表面，不再使用渐变。产品图于 2026-11-02 用当时源码重新渲染。[设计与验证](docs/ui-michka-slate-2026-10-22.md) · [历史 ULTRA 记录](docs/ui-ultra-release-2026-10-14.md)。
- **前一阶段界面基线 `7647d9b`**：CUKTECH 六页横屏、连续阻尼与新鲜度修复；模板构建、主机回归、静态检查、烧录哈希与短时串口观察已完成。[完整验证记录](docs/skills-workflow-2026-10-14.md)。
- **历史质量优化与 1.2.10 部署（2026-10-25）**：历史质量缺口、UI 非阻塞读取、统一回归入口及包身份检查，见[优化验证记录](docs/optimization-2026-10-25.md)。上方版本和校验值由构建自动生成；固件已烧录、FPK 1.2.10 已部署，配置／配对／证书保留及短采样通过，72 小时长测待做。此前 1.2.9 的部署证据见[控制器温度记录](docs/nas-hba-temperature-2026-10-24.md)。
- **历史 NAS 与设备证据**：[FPK 性能和 1.2.7 阶段记录](docs/fpk-performance-2026-10-12.md)、[1.2.4 发布记录](docs/release-1.2.4.md)、[架构重构](docs/architecture-refactor-2026-10-13.md)、[触控调度](docs/perf-touch-2026-10-12.md)和[交互优化](docs/perf-system-motion-2026-10-12.md)保留各自的源码、产物和验收范围。

</details>

## 已知限制与开放项

### 设计上就存在的边界

- 时序：NAS 采样 1 秒、板端轮询 200 毫秒、UI 数据帧最小间隔 100 毫秒、读数动效 32 毫秒一帧；刷新快于采样不会产生新数据。
- 均值与限速只作用于屏上读数：五秒时间加权会摊平短脉冲，限速会推迟尖峰到达；图表、峰值、量程与诊断保留原始值。
- 曲线按秒采样：板端环形缓冲 600 点，NAS 端 `/history` 默认只保留 300 行；两边都只在内存里，重启即空。
- 快照读侧非阻塞、写侧持锁拷贝：清单越大，单次提交持锁越久，极端清单下 UI 会拿到上一帧。
- 证书只钉配对时人工核对的那一枚，不做公共 CA 链校验并跳过 CN 校验（换 IP 不影响信任）；NAS 换证书必须重新配对。
- 容器数据默认关闭，开启后需要 root 辅助进程读 `docker.sock`；不开启时没有容器数据可显示。
- 管理面同 UID 可伪造网关身份头，这是部署边界而非待修缺陷。
- 目标形态唯一：1024×600 横屏；其他分辨率与竖屏不在支持范围。

### 仍开放的验收（未见通过记录）

| 开放项 | 现状 |
| --- | --- |
| 真实 72 小时长测 | 未完成；曾中断，只保留短时心跳 |
| 掉电与 NVS 回退 | 24 KiB NVS 备份未演练；旧格式迁移与真实掉电未测 |
| 真实 LVGL 内存耗尽恢复 | 默认构建先触发断言；只验证过调用者收 NULL 的回退 |
| 真实 NAS 上的配对、换证、撤销 | 未实机验收；1.2.11 在真实 NAS 的升级仓库内只有「未做」记录 |
| 物理屏与真实手指触控 | 手机光学录像已证明网络页数字行带的大跳变帧为 25/297（8.4%），但未拍到手指操作与响应；`capture-board` 不可用，P50 约 16.56 毫秒、P95 仍 28–37 毫秒，不宣称全程 60 FPS |
| 配网 20+ 热点实机滚动 | 主机 `10-wifi-dense` 回归通过；实机列表滚动与「共 N 个」提示未逐条看 |
| 硬件与权限矩阵 | MPT IO Unit、ZFS、卸载重装、多机型未覆盖 |
| 主机预览的证明力 | 板级接口是替身，预览通过不等于设备通过；栈检查只给静态下界 |

证据与编号见[当前待办](docs/todo-implementation-2026-10-23.md)、[验证指南](docs/verification.md)、[发布审计](docs/code-audit-2026-11-03.md)与[历史审计矩阵](docs/open-items-2026-10-11.md)。

## 常见问题

| 现象 | 检查入口 |
| --- | --- |
| 数字比 NAS 面板慢半拍或尖峰被压平 | 五秒时间加权均值与十进限速的设计取舍；图表、峰值与诊断仍是原始值，见[读数与动效](#读数与动效) |
| 应用无法安装、启用或更新 | 应用中心日志、`python312`、平台兼容性与端口冲突；见[应用排障](nas/fpk/README.md#装不上起不来的时候) |
| 容器没有数据 | 容器采集开关、能力矩阵、Docker Socket 与辅助进程；未启用／无权限不等于零容器 |
| 开发板无法连接 NAS | NAS 地址、实际遥测端口、监听状态与网络；区分连接、TLS 和令牌错误 |
| 指纹改变或设备被撤销 | 核对当前证书，按配对流程重新授权 |
| 温度、SMART 或 ZFS 缺失 | 驱动、hwmon、工具与权限；负温与 0 °C 是有效读数，缺失不会伪装成它们 |
| 名称缺字、屏幕冻结或画面异常 | 字库覆盖、PSRAM、任务栈、IDF 与驱动配置；见[验证说明](docs/verification.md) |

## 文档导航

- **michka 迁移规划（完整客户端未交付）**：[文档入口](docs/michka/README.md) · [PRD](docs/michka/PRD.md) · [架构](docs/michka/ARCHITECTURE.md) · [验收](docs/michka/ACCEPTANCE.md) · [上游协议继承](docs/michka/LICENSING.md)

| 想做什么 | 文档 |
| --- | --- |
| 理解读数为什么这样动 | [ADR-0014 线性计数](docs/adr/0014-telemetry-linear-counter.md) · [ADR-0015 滑动均值与单位](docs/adr/0015-sliding-readouts.md) · [ADR-0016 逐帧过渡与限速](docs/adr/0016-linear-live-telemetry.md) · [ADR-0017 上行限速与 KB 取整](docs/adr/0017-tx-slew-and-integer-kb.md) · [全部 ADR](docs/adr/README.md) |
| 全面理解产品、界面与工程设计 | [设计总览（2026-10-14 基线，栈版本与截图已落后于当前实现）](docs/design-overview-2026-10-14.md) |
| 安装与维护 NAS 应用 | [飞牛应用](nas/fpk/README.md) · [可选独立采集器（SSH + systemd）](nas/README.md) |
| 理解当前界面与动效 | [michka 石板灰](docs/ui-michka-slate-2026-10-22.md) · [读数参考（UniFi）](docs/ui-unifi-readout-references.md) · [ULTRA 配色（历史）](docs/ui-cuktech-ultra-2026-10-14.md) · [原生裁剪揭示与帧率](docs/ui-drag-lvgl96-2026-10-24.md) |
| 复现产品图与主机检查 | [截图来源](docs/images/ui-michka-slate-2026-10-22/README.md) · [预览工具](tools/preview/README.md) |
| 实机验收口径与降级 | [设备验收记录](docs/agents/device-acceptance.md) · [验证指南](docs/verification.md) |
| 查看最新验证和剩余事项 | [当前待办](docs/todo-implementation-2026-10-23.md) · [发布审计](docs/code-audit-2026-11-03.md) · [本轮待办实施验收](docs/ui-todo-validation-2026-10-23.md) · [此前已发布的 UI 验证](docs/ui-validation-2026-10-23.md) · [历史审计矩阵](docs/open-items-2026-10-11.md) |
| 理解源码与架构 | [固件](components/fnos_monitor/) · [共享 UI](components/fnos_monitor/ui_kit/) · [原生 UI 架构](docs/ui-v12-lvgl-native.md) · [模块与边界](docs/architecture-modules-2026-11-02.md) · [ADR](docs/adr/README.md) |
| 配置显示与资源 | [Kconfig](components/fnos_monitor/Kconfig) · [硬件清单验证](docs/ui-hardware-adaptive-audit-2026-10-08.md) |
| 参与工程协作 | [术语表](GLOSSARY.md) · [领域约定](docs/agents/domain.md) · [任务入口](docs/agents/issue-tracker.md) |
| 回顾旧设计与发布 | [1.2.4](docs/release-1.2.4.md) · [历史 UI](docs/archive/ui/README.md) |

字体 C 文件已生成，可直接构建。改界面文案或字库后运行 `bash tools/gen_fonts.sh` 并重新预览；字体来源与可扩展字符范围见[预览说明](tools/preview/README.md#边界与坑)。

## 许可证

项目自有固件、采集器与飞牛应用采用 [Apache License 2.0](LICENSE)。[第三方组件清单](components/fnos_monitor/ui_kit/third_party/README.md)说明 Damped Springs（Ryan Juckett，zlib-style）与 d3-shape 的 `curveBasis` 派生实现（Mike Bostock，ISC）；LVGL / cJSON 为 MIT；Inter、Noto Sans SC、Chakra Petch 字体为 SIL OFL，相关许可保留在 [fonts/](components/fnos_monitor/fonts/)。

**michka 迁移部分继承上游 CC BY-NC 4.0（署名—非商业性使用）**：michka 原始材料及其衍生修改保留上游许可、作者与修改记录，不适用本项目自有代码的 Apache-2.0 声明。现有独立代码和第三方依赖仍保留各自许可；本轮没有替换上游许可、没有把 michka 代码并入本仓库发布。
