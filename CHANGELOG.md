# Changelog

## [Unreleased]

### Changed

- 版本标签触发固件构建后，CI 将完整烧录包和调试附件上传到草稿，由 NAS 校验后发布。重复运行时保留已有草稿和已发布版本。

### Fixed

- 恢复 `CONFIG_FNOS_SOAK_DIAG` 生产默认关闭：Kconfig 默认改回 `n`，`sdkconfig.defaults` 设为 `n`，保留显式启用路径并同步文档与 `tools/test_soak_diag_config.py` 配置不变式测试。
- 脱敏 `docs/device-acceptance-2026-12-09.md` 与本地取证说明中的私网 IP/个人路径，收窄 `docker_launch.py` 与 `_common.sh` 异常捕获并记录健康探测调试原因，同步重打包 `nas/fpk/nasscreencompanion.fpk` 并更新 `release.json` 与 `README.md` 校验值对齐源码。
- 为 root Docker/MPT reader 重建增加冷却间隔（`READER_REBUILD_INTERVAL=1.0s`）：冷却期内复用当前健康 reader，仅窗口结束后回收重建，避免降权服务高频 `N` 触发 root fork；同步 README 与 `nas/fpk/test_docker_recovery.py` 限流属性测试，并重建 `nas/fpk/nasscreencompanion.fpk`。

验证：`python3 tools/test_soak_diag_config.py`、`python3 -W error::ResourceWarning nas/fpk/test_docker_recovery.py`、相关 host 检查。

风险与回滚：显式开启诊断需独立 sdkconfig；reader 异常重建最多延迟一个冷却间隔。回滚可还原上述配置、`docker_launch.py`、测试、文档与打包产物。
