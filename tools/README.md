# tools/ —— W800 固件打包 / 烧录（自足，零 SDK 引用）

| 文件 | 来源 | 用途 |
| ---- | ---- | ---- |
| `flash-full.py` | w800-rtt-demo 实战版改写 | 全片 fls 烧录（ESC 弹幕自适应同步 + 1M 切速 + xmodem-1k） |
| `pack-fls.sh` | 本项目改写 | `zephyr.bin → zephyr.img → zephyr.fls`（三段式，app 区 0x0800f400） |
| `wm/flash.py` | WM_IoT_SDK `tools/wm/flash.py`（Apache-2.0） | BootROM 传输实现（xdownload/erase/baudrate/reboot） |
| `wm/bin2img.py` | WM_IoT_SDK `tools/wm/bin2img.py`（Apache-2.0） | bin → img（镜像头 0x800F000 / run 0x800f400） |
| `ota-img-check.py` | w800-rtt-demo | 镜像头本地预检（pack 内置调用） |
| `firmware/bootloader.img` | WM_IoT_SDK 示例构建产物 | 三段式 fls 第一段 |
| `firmware/partition_table.img` | WM_IoT_SDK 示例构建产物 | 三段式 fls 第三段 |

> 硬规矩：**禁止**改回引用外部 SDK 路径（`WM_IOT_SDK` 等环境变量一律无效）。

## 流程

```shell
# 1. 构建（产物 build/zephyr/zephyr.bin）
./scripts/build.sh
# 2. 打包 + 预检
bash tools/pack-fls.sh
# 3. 烧录（先按住 RESET，起脚本后松开；app 在跑则长按 3 秒松手）
python3 tools/flash-full.py build/zephyr/zephyr.fls
# 4. 看串口（<device> 为实际串口）
python3 -m serial.tools.miniterm <device> 115200
```

pip 依赖：`pyserial pyprind xmodem colorama`（flash.py/bin2img.py 的 import 全部
为标准库或上述 pip 包）。
