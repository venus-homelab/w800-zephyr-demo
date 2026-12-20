#!/bin/bash
# pack-fls.sh —— zephyr.bin → zephyr.img → zephyr.fls 一键打包（零 SDK 引用）
#
# 用法: bash tools/pack-fls.sh [build-dir] [ver-string]
#   build-dir 默认 <repo>/build/zephyr（Zephyr 默认构建产物目录）
#   ver-string 默认取仓库根 VERSION 文件（写进 img 头，设备侧可见）
#
# 三段式 fls（BootROM 烧录用）= bootloader.img + <app>.img + partition_table.img
# bootloader/分区表来自 WM_IoT_SDK 示例工程构建产物（Apache-2.0，已复制进
# tools/firmware/），app 链接在 0x0800f400（bootloader 只认 app 区），
# 参数复刻 w800-rtt-demo 的 build-f-plan.sh / pack-fls.sh 验证值。
set -e

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$SCRIPT_DIR/.." && pwd)
BUILD=${1:-$REPO/build/zephyr}
BIN="$BUILD/zephyr.bin"
IMG="$BUILD/zephyr.img"
FLS="$BUILD/zephyr.fls"

VER=${2:-$(cat "$REPO/VERSION" 2>/dev/null || echo dev)}

BOOT="$SCRIPT_DIR/firmware/bootloader.img"
PTAB="$SCRIPT_DIR/firmware/partition_table.img"

[ -f "$BOOT" ] || { echo "[FATAL] bootloader.img 不存在: $BOOT"; exit 2; }
[ -f "$PTAB" ] || { echo "[FATAL] partition_table.img 不存在: $PTAB"; exit 2; }
[ -s "$BIN" ]  || { echo "[FATAL] zephyr.bin 不存在或为空: $BIN（先跑 scripts/build.sh）"; exit 2; }

# W800 烧录链要求 payload 4 字节对齐（非对齐会校验失败/写入异常）
python3 - "$BIN" <<'PYEOF'
import sys
p = sys.argv[1]
d = open(p, 'rb').read()
pad = (-len(d)) % 4
if pad:
    open(p, 'wb').write(d + b'\x00' * pad)
    print(f"[pack] bin padded {pad} bytes -> {len(d)+pad}")
PYEOF

echo "[pack] ver=$VER"
python3 "$SCRIPT_DIR/wm/bin2img.py" \
    --input-binary "$BIN" \
    --output-name "$IMG" \
    --compress-type 0 --image-type 1 \
    --image-header 0x800F000 --run-address 0x800f400 \
    --update-address 0x8131000 --next-image-header 0 --upd-no 0 \
    --version-string "$VER" --bootloader-config-flags 0x3 > /dev/null

python3 "$SCRIPT_DIR/ota-img-check.py" "$IMG" | tail -2

cat "$BOOT" "$IMG" "$PTAB" > "$FLS"
ls -la "$IMG" "$FLS"
echo "[pack] OK → $FLS"
echo "[pack] 烧录用: python3 $SCRIPT_DIR/flash-full.py $FLS"
