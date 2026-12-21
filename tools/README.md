# tools/ —— W800 固件打包 / 烧录（自足，零 SDK 引用）

| 文件 | 来源 | 用途 |
| ---- | ---- | ---- |
| `flash-full.py` | w800-rtt-demo 实战版改写 | 全片 fls 烧录（ESC 弹幕自适应同步 + 1M 切速 + xmodem-1k） |
| `pack-fls.sh` | 本项目改写 | `zephyr.bin → zephyr.img → zephyr.fls`（三段式，app 区 0x0800f400） |
| `wm/flash.py` | WM_IoT_SDK `tools/wm/flash.py`（Apache-2.0） | BootROM 传输实现（xdownload/erase/baudrate/reboot） |
| `wm/bin2img.py` | WM_IoT_SDK `tools/wm/bin2img.py`（Apache-2.0） | bin → img（镜像头 0x800F000 / run 0x800f400） |
| `ota-img-check.py` | w800-rtt-demo | 镜像头本地预检（pack 内置调用） |
| `ota-send.py` | 本项目 | 串口 OTA 发送器（ACK 分块 64B，配合设备 `ota` shell 命令） |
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


## OTA（串口，不打烧录链路）

设备端 `ota` shell 命令：`ota begin <padded_total>` → `ota commit` → `ota info` → `ota abort`。

```shell
# 1) 构建 + 打包出 img（同烧录件）
./scripts/build.sh && bash tools/pack-fls.sh
# 2) 设备在 shell 提示符态（串口 <device>）；发送并自动 commit
python3 tools/ota-send.py build/zephyr/zephyr.img --commit
#    （不加 --commit 则只写 app_ota 分区，之后在设备 shell 手动 `ota commit`）
```

流程：`ota-send.py` 发 `ota begin <padded_total>`（padded = img 长度向上取 64 倍）
→ 设备回 `OTA READY total=<n>` → PC 按 64B 分块发送、每块等设备回 ACK(0x06)
→ 收齐后设备校验并回 `OTA OK len=<n> crc=<x>`（失败 `OTA ERR err=<负数>`）
→ `ota commit`：RAM 自搬（.ramfunc 段）把 app_ota 镜像搬进 app 区 + WDT 复位
→ bootloader 起新固件。

注意：
- 设备仍在跑旧固件（app 区）时接收；`ota commit` 才会覆盖 app 区并复位。
- 镜像格式与 SDK wm_ota_ops 一致（magic 0xA0FFFF9F、64B 头、
  hd_checksum / org_checksum = 反转 CRC32 —— 即标准 CRC32 的按位取反）。
- 官方 bootloader 本身不做“app_ota 自动更新”（其更新标志由 wm_ota_ops_reboot
  置位，我们不走那条），所以这里用自搬而不是指望 bootloader。

pip 依赖：`pyserial pyprind xmodem colorama`（flash.py/bin2img.py 的 import 全部
为标准库或上述 pip 包）。
