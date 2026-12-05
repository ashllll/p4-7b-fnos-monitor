# UniFi 遥测面板与数字计数参考

## Ubiquiti 官方界面

UniFi Network 9.1 的官方介绍把实时吞吐列为移动端仪表盘的主要读数。公开展示可用于比较信息层次。官方资料没有给出数字插值公式、动画时长或采样窗口。[Ubiquiti 官方介绍](https://www.youtube.com/watch?v=C90of4xPN0k)

## UnPoller 的 USG Insights 面板

UnPoller 是显示 UniFi 遥测的社区项目，Grafana 面板按 MIT 许可发布。USG Insights 把 CPU 和内存占用放在带面积趋势的数字面板上，用最近一个有效点作读数。WAN 面板分别对接收和发送累计字节计算窗口速率，以 B/s 表示，并为两个方向设置独立图例。P4 参考这种当前值与历史趋势的分工，继续以设备自身的模块状态判断读数是否有效。[CPU 与内存面板](https://github.com/unpoller/dashboards/blob/1c979584361caa6dcb99432352be2fe902f036d2/v2.0.0/UniFi-Poller_%20USG%20Insights%20-%20Prometheus.json#L808-L862) · [WAN 查询与图例](https://github.com/unpoller/dashboards/blob/1c979584361caa6dcb99432352be2fe902f036d2/v2.0.0/UniFi-Poller_%20USG%20Insights%20-%20Prometheus.json#L1577-L1713) · [MIT 许可](https://github.com/unpoller/dashboards/blob/1c979584361caa6dcb99432352be2fe902f036d2/LICENSE)

## CountUp.js 的线性模式

CountUp.js 提供可复核的数值动画。关闭 `useEasing` 时，每帧按已用时间在起点和终点之间线性插值，然后按显示精度舍入。目标改变时，它用当前帧值重新起算。这套机制既能显示中间值，又允许下载速率在动画中途反向。[更新目标](https://github.com/inorganik/countUp.js/blob/a47732056085af3e0e81374db71e088dddf17362/src/countUp.ts#L277-L290) · [计算并输出每帧](https://github.com/inorganik/countUp.js/blob/a47732056085af3e0e81374db71e088dddf17362/src/countUp.ts#L294-L323) · [MIT 许可](https://github.com/inorganik/countUp.js/blob/a47732056085af3e0e81374db71e088dddf17362/LICENSE.md)

P4 在现有 LVGL 控件里实现线性计数，使用等宽数字和固定基线。CountUp.js 的默认配置是 2 秒并启用缓动。一般数值控件的计数时间和显示节拍由 P4 选定。[CountUp.js 默认配置](https://github.com/inorganik/countUp.js/blob/a47732056085af3e0e81374db71e088dddf17362/src/countUp.ts#L68-L74) · [采样窗口](adr/0015-sliding-readouts.md) · [P4 数字呈现](adr/0014-telemetry-linear-counter.md)

## Motion 的数字示例

AnimateNumber 使用布局动画，可以分别控制字形的位置、透明度和布局。P4 对持续采集的 CPU 和网速按最近五秒计算滑动均值，每个新均值从当前读数按时间线性补间，每帧先算数值再格式化字形。组件来自 Motion+；P4 的实现使用本地 LVGL 显示线程。[官方数字示例](https://motion.dev/docs/react-animate-number) · [P4 的显示时序](adr/0016-linear-live-telemetry.md)
