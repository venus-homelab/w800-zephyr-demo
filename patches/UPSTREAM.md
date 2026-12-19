# vendor/zephyr 版本锁定

- **版本**：v3.7.0（LTS）
- **来源**：https://github.com/zephyrproject-rtos/zephyr.git（tag `v3.7.0`，shallow clone）
- **重建**：`bash scripts/bootstrap-zephyr.sh`（可用 `ZEPHYR_TAG` 覆盖）
- **补丁策略**：架构层/SoC/驱动/板级全部走本仓库 out-of-tree module
  （`module.yml` + arch_root/soc_root/board_root），目标 **vendor 零补丁**。
  若后续被迫 patch vendor（预期：arch Kconfig 注册），补丁放本目录
  `patches/NNNN-*.patch` 并在此登记。
