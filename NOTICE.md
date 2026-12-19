# NOTICE

- `tools/wm/flash.py`、`tools/wm/bin2img.py`：复制自 WinnerMicro WM_IoT_SDK
  （Apache License 2.0），未修改协议逻辑。
- `tools/firmware/bootloader.img`、`tools/firmware/partition_table.img`：
  WM_IoT_SDK 示例工程的构建产物（Apache License 2.0）。
- `tools/flash-full.py`、`tools/pack-fls.sh`、`tools/ota-img-check.py`：
  基于 w800-rtt-demo 同名工具改写（本项目去 SDK 化）。
- `vendor/zephyr/`：Zephyr Project 上游源码（Apache License 2.0），
  由 scripts/bootstrap-zephyr.sh 生成，不入库；版本见 patches/UPSTREAM.md。
