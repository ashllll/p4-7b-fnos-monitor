# fnOS Monitor · 飞牛 NAS 监控屏

[![固件构建与主机回归](https://github.com/ashllll/p4-7b-fnos-monitor/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ashllll/p4-7b-fnos-monitor/actions/workflows/ci.yml)

用一块 **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B** 常显飞牛 NAS 的负载、网速、容量和温度。NAS 上的「飞牛监控」负责采集，开发板通过 Wi-Fi 读取数据，在本机用 LVGL 绘制六个页面。日常查看不用打开浏览器，也不用把 NAS 管理员密码交给开发板。

[下载飞牛监控 FPK](nas/fpk/nasscreencompanion.fpk?raw=1) · [下载开发板固件](https://github.com/ashllll/p4-7b-fnos-monitor/releases/latest) · [快速开始](#快速开始) · [界面预览](#界面预览) · [从源码构建](#从源码构建) · [常见问题](#常见问题)

![总览页显示 CPU 与内存仪表、设备状态、负载趋势、网络吞吐、存储容量和最高温度](assets/readme/04-healthy-p0.png)

[主机预览工具](tools/preview/README.md)用固件的 LVGL 界面代码和默认 `michka` 主题生成了本页配图。示例数据均为模拟值，Wi-Fi 状态与 NAS 在线状态可独立变化。

## 快速开始

### 先确认设备和网络

| 项目 | 要求 |
| --- | --- |
| 开发板 | ESP32-P4 7B，P4 芯片 rev3.x，32 MB Flash，7 英寸 1024 × 600 横屏 |
| NAS | [安装包清单](nas/fpk/nasscreencompanion/manifest)声明支持 x86，最低 fnOS 版本 `1.2.0701`，依赖 `python312` |
| 网络 | 开发板通过板载 ESP32-C6 连接 2.4 GHz Wi-Fi，能访问 NAS 的遥测端口，默认 `8798` |

> **首次配对前先确认 NAS 地址。** 通用固件使用 `nas.local`。屏幕可以选择 Wi-Fi 和输入六位配对码，无法编辑 NAS 地址或端口。如果开发板无法把 `nas.local` 解析到你的 NAS，或要为应用设置自定义端口，请先[设置地址并构建固件](#从源码构建)。

### 1. 在 NAS 安装「飞牛监控」

1. 在 fnOS 应用中心安装 `python312`，再通过「手动安装」上传 [`nasscreencompanion.fpk`](nas/fpk/nasscreencompanion.fpk?raw=1)。
2. 首次安装保留「内网所有网卡」、端口 `8798`、「配对令牌」和 HTTPS。需要查看 Docker 容器时，开启「采集容器状态」。
3. 从飞牛桌面打开「飞牛监控」。在「能力矩阵」查看这台 NAS 能读到的项目，在「诊断」检查服务状态。

<details>
<summary>核对 FPK 版本与下载完整性</summary>

<!-- fpk-metadata:start -->
仓库当前安装包版本 **1.2.11**，大小 **109293 字节**，SHA-256：

```text
392582555e648f029eb4e2cb0a7f439a1a79614ae1b8dda4e04b14fe31f6283f
```
<!-- fpk-metadata:end -->

[安装包元数据](nas/fpk/release.json)与上面的校验值由[同一个脚本](nas/fpk/release_metadata.py)从安装包生成。应用升级、权限和日志见[飞牛应用说明](nas/fpk/README.md)。

</details>

<a name="最近迭代与版本边界"></a>

### 2. 烧录开发板

| 使用场景 | 下载和操作 |
| --- | --- |
| 首次烧录 | 在[最新正式版](https://github.com/ashllll/p4-7b-fnos-monitor/releases/latest)下载 `fnos-monitor-vX.Y.Z-full.zip`，解压后按 `FLASH.txt` 操作 |
| 已确认分区布局一致，只更新应用 | 下载 [`fnos_monitor.bin`](https://github.com/ashllll/p4-7b-fnos-monitor/releases/latest/download/fnos_monitor.bin)，应用起始地址为 `0x10000` |
| 自定义 NAS 地址、端口或主题 | 使用[源码构建流程](#从源码构建)，再回到下一步配对 |

使用 ESP-IDF 5.5.5 配套的 esptool，在解压后的完整包目录执行以下命令。将 `PORT` 换成这块开发板的串口。

```bash
esptool.py --chip esp32p4 -p PORT -b 460800 write_flash @flash_args
```

包内的 `flash_args` 指定了引导程序、分区表和应用的写入位置。`@` 后面应填写这个文本文件，不能用 `flasher_args.json`。**不要整片擦除 Flash**，否则会清除 [NVS 分区](partitions.csv)中的 Wi-Fi 和配对记录。

固件与 FPK 各自编号。固件版本以 [Release 标签](https://github.com/ashllll/p4-7b-fnos-monitor/releases)为准。当前[构建配置](CMakeLists.txt)将 `App version` 设为 `0.1.0`。要核对下载的镜像，请比对发布页对应文件的 SHA-256。

### 3. 连接 Wi-Fi 并配对

1. 点屏幕顶栏的 Wi-Fi 按钮，选择热点并连接。也可以从「设置 → Wi-Fi 设置」进入。
2. 在 NAS 管理页打开「设备配对」，点「生成配对码」。六位码有效期为 **5 分钟**，只能用一次。
3. 点开发板顶栏的「配对」，输入六位码并点「确认」。
4. 默认开启 HTTPS。对照 NAS 管理页「设备配对 → 传输加密」中的 SHA-256 指纹，逐段核对屏上的四行字符。**完全一致才点「接受并配对」**。有任何差异就点「取消」，检查地址和证书。

| 在屏幕输入配对码 | 核对开发板算出的证书指纹 |
| --- | --- |
| ![六位数字键盘，底行有删除、零和确认](assets/readme/07-pair-code.png) | ![核对证书指纹界面，图中指纹仅为示例](assets/readme/07-pair-confirm.png) |

显示「已配对」后，点「设置」进入「设置与诊断」。核对「端点」，观察「轮询结果」的成功次数是否增加，以及「数据年龄」是否持续更新。顶栏显示在线时，某个采集项仍可能缺失或过期。

## 界面预览

点底栏或横向滑动切页。总览适合看趋势和峰值，其余五页用于定位具体设备。设备增减时，清单按实际数量调整。长名称会换行，长清单可以上下滚动。详情保留打开时的读数，重新打开可查看新值。

| 页面 | 可以查看或操作 |
| --- | --- |
| 总览 | CPU、内存、运行时间、容器和阵列状态，网络吞吐、卷占用与最热设备 |
| 存储 | 按卷、阵列或磁盘筛选，查看剩余空间、阵列降级与恢复进度、读写速率和可用的 SMART 状态 |
| 网络 | 主网口上下行、双向合计、采集延迟、双线趋势和各接口状态 |
| 系统 | 按容器或硬件筛选，查看服务运行状态和各设备的温度摘要 |
| 温度 | 先看最热来源，点多通道设备展开每路读数。单通道设备直接显示温度 |
| 告警 | 按严重、警告、提示筛选事件。没有告警时查看采集体检 |

<details>
<summary>展开存储、网络、系统、温度、告警和诊断示例</summary>

| 存储 | 网络 |
| --- | --- |
| ![存储页分栏列出存储卷、阵列健康和磁盘活动](assets/readme/02-live-p1.png) | ![网络页显示双线吞吐趋势、采集延迟和接口状态](assets/readme/02-live-p2.png) |
| **系统** | **温度** |
| ![系统页并列显示容器服务和硬件温度](assets/readme/04-healthy-p3.png) | ![温度页按设备汇总多个通道](assets/readme/02-live-p4.png) |
| **告警** | **设置与诊断** |
| ![告警页按严重程度列出容量、容器和阵列事件](assets/readme/02-live-p5.png) | ![设置与诊断页显示端点、轮询结果、数据年龄和运行信息](assets/readme/06-diagnostics.png) |

</details>

### 读数与动效

下载速度短暂冲高时，趋势图上可能出现尖峰，主读数却只升了一点。采样、轮询和显示各有自己的更新节奏。

| 环节 | 默认行为 |
| --- | --- |
| NAS 采样 | 飞牛监控每秒采集一次，可在应用中修改 |
| 开发板轮询 | 默认间隔 200 ms。重复读到同一份采样不会重复计入均值 |
| 屏幕显示 | CPU 取最近 1 秒的时间加权均值，主网口上下行取最近 5 秒。主读数每秒取一次最新目标，只有变化的数位会滚动 |

完整动效下，CPU 显示值每秒最多变化 8 个百分点，网速按数量级限制变化速度。CPU 数字与圆环使用同一个目标值。显示平滑不改变历史采样、峰值或告警判定。想让数字直接落到目标值，可在「设置与诊断」中下滑，点「动效」切到「精简」。

[读数窗口](components/fnos_monitor/fnos_readout.h) · [数字滚动规则](docs/adr/0018-live-digit-roll.md) · [仪表与曲线](docs/adr/0020-live-instruments.md) · [取值节拍](docs/adr/0021-s3-cadence.md)

## 常见问题

| 现象 | 先做什么 |
| --- | --- |
| 找不到热点 | 确认路由器开启 2.4 GHz。热点多时向下滚动查看完整列表 |
| 管理页能打开，板上却显示「读证书失败」 | 检查 `nas.local` 解析、局域网互通、应用监听地址和遥测端口。只监听 `127.0.0.1` 时，板子无法连接 |
| 更换了 NAS 地址或证书 | 已保存的配对优先于编译默认值。先确认新地址和证书来源，按[更换地址或证书的说明](nas/fpk/README.md#换-ip--换证书会怎样)处理 |
| 配对已被撤销 | 在 NAS 重新生成配对码。在板端点「已配对 → 解除配对」并再次确认，再重新配对。板端清除记录和 NAS 撤销令牌是两个操作 |
| 屏幕在线，但有旧值或空白 | 在 NAS「能力矩阵」检查对应来源和权限。旧值表示保留的上次读数，缺测也不能当成零。容器采集默认关闭 |
| 设备清单或数据量过大 | 查看诊断提示。固件按实际清单分配空间，默认整帧上限为 256 KiB，单份快照存储预算为 1 MiB。参数见 [Kconfig](components/fnos_monitor/Kconfig) |

## 从源码构建

安装并激活 **ESP-IDF 5.5.5**，确保当前终端可用 Python、CMake、Ninja 和 RISC-V 工具链。仓库的 [`sdkconfig.defaults`](sdkconfig.defaults) 已选择 `esp32p4` 和 `michka` 主题，[依赖锁](dependencies.lock)固定 LVGL 9.6.0 和 esp_lvgl_adapter 0.7.3。

```bash
git clone https://github.com/ashllll/p4-7b-fnos-monitor.git
cd p4-7b-fnos-monitor
```

**使用通用配置时可以跳过这一步。** 固件找不到 `fnos_config.h` 时会自动读取[配置模板](components/fnos_monitor/fnos_config.example.h)。需要自定义地址或端口时，先创建本地配置文件。下面的命令会保留已有配置。

```bash
cd components/fnos_monitor
test -f fnos_config.h || cp fnos_config.example.h fnos_config.h
cd ../..
```

将 `fnos_config.h` 中的 `FNOS_HOST` 改为开发板能访问的主机名或 IPv4 地址，不带协议、端口或路径。使用飞牛应用时，将 `FNOS_PORT` 设为实际遥测端口，保留空的 `FNOS_TOKEN`，在屏幕完成配对。配对先尝试 `8798`。连接失败或响应状态码不是 `200` 时，固件才会尝试配置中另一个端口。

在仓库根目录构建并检查依赖锁。若出现差异，先核对依赖变动再烧录。已有的 `sdkconfig` 会覆盖对应默认值，可用 `./idf.sh menuconfig` 检查主题和轮询间隔。

```bash
./idf.sh build
git diff --exit-code -- dependencies.lock
```

确认串口后，将下面的 `PORT` 换成开发板串口。烧录完成后按[配对步骤](#3-连接-wi-fi-并配对)操作。

```bash
./idf.sh -p PORT flash
./idf.sh -p PORT monitor
```

请将真实配置、含凭据的固件、NVS 备份和串口日志留在本地。

### 架构与数据流

| 任务 | 源码入口 |
| --- | --- |
| NAS 采集和发布快照 | [采集器](nas/fpk/nasscreencompanion/app/server/fnos_collector.py) → [遥测快照](nas/fpk/nasscreencompanion/app/server/telemetry_snapshot.py) → [服务端](nas/fpk/nasscreencompanion/app/server/nas_companion_server.py) |
| 开发板联网与信任 | [Wi-Fi](components/fnos_monitor/fnos_net.c) 和 [配对](components/fnos_monitor/fnos_pair.c)。默认模式下，首次通过 HTTP 请求 `/api/v1/identity` 取得公开证书，核对指纹后通过 HTTPS 换取设备令牌 |
| 读取状态与历史 | [轮询任务](components/fnos_monitor/fnos_data.c)读取 `/api/v1/status` 和 `/api/v1/history`，[快照解析](components/fnos_monitor/fnos_snapshot.c)处理数据边界 |
| 绘制与交互 | [启动入口](main/main.cpp) 初始化屏幕和任务。[六页界面](components/fnos_monitor/fnos_ui.c) 通过 [ui_kit](components/fnos_monitor/ui_kit/) 绘制，LVGL 线程只读本地快照 |

另有可选的[独立 Python 采集器](nas/README.md)，默认使用 HTTP `8799`，需要配置令牌，不支持飞牛应用的六位码配对。使用 FPK 无需运行 `nas/install.sh`。

### 开发与验证

先完成一次固件构建，主机预览需要 `build/config/sdkconfig.h`。以下命令在仓库根目录分别执行。

```bash
python3 tools/stack_check.py
bash tools/preview/run.sh out-docs
python3 nas/fpk/release_metadata.py
python3 nas/fpk/verify_package_sources.py
bash tools/verify_all.sh --ci
```

- [预览工具](tools/preview/README.md)将样张写入 `tools/preview/out-docs/`。本页配图保留了同名渲染文件，便于按场景复核。修改屏幕文案或字号后，先运行 `bash tools/gen_fonts.sh` 再预览。
- [CI 工作流](.github/workflows/ci.yml)会在 PR 和 `main` 更新时构建固件并运行检查。`v*` 标签通过检查后发布通用固件。FPK 使用 [`nas/fpk/build.sh`](nas/fpk/build.sh) 单独打包。
- 栈检查给出静态下界。主机预览可检查布局、字形、清单变化和交互逻辑。触摸、实屏显示和长期运行需要[单独实机验证](docs/agents/device-acceptance.md)。

## 许可证

项目自有代码采用 [Apache-2.0](LICENSE)。默认主题源自 Michael DALLA RIVA 和 Patrick DUQUESNOY 的 [michka](https://github.com/michaeldallariva/michka)。原始材料及衍生修改遵循 [CC BY-NC 4.0 非商业许可和署名要求](docs/michka/LICENSING.md)。

[第三方组件清单](components/fnos_monitor/ui_kit/third_party/README.md)列出 LUMEN 动画核心（[AGPL-3.0](components/fnos_monitor/ui_kit/third_party/lumen/LICENSE.upstream)）、Damped Springs 和 d3-shape 的许可。字体许可见 [fonts](components/fnos_monitor/fonts/)。
