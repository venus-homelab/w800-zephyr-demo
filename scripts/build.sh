#!/bin/bash
# build.sh —— 构建 W800 Zephyr demo（无需 west，vendor/zephyr + 本仓库 module）
#
# 用法：./scripts/build.sh [额外 cmake 参数...]
# 产物：build/zephyr/zephyr.bin（再经 tools/pack-fls.sh 打包烧录）
set -e
REPO=$(cd "$(dirname "$0")/.." && pwd)
TOOLCHAIN=${CSKY_TOOLCHAIN:-$HOME/homelab/tmp/csky-tools}
BOARD=${BOARD:-hh_slnpt10x}

if [ ! -d "$REPO/vendor/zephyr" ]; then
    echo "[FATAL] vendor/zephyr 不存在，先跑 bash scripts/bootstrap-zephyr.sh" >&2
    exit 2
fi
export ZEPHYR_BASE="$REPO/vendor/zephyr"
export PATH="$TOOLCHAIN/bin:$PATH"

# vendor 补丁幂等应用（bootstrap 后被还原/换机重建时兜底）
if [ -z "$(git -C "$ZEPHYR_BASE" status --porcelain 2>/dev/null)" ]; then
    for p in "$REPO"/patches/0*.patch; do
        [ -e "$p" ] || continue
        echo "[build] apply vendor patch: $(basename "$p")"
        git -C "$ZEPHYR_BASE" apply "$p"
    done
fi

cmake -B "$REPO/build" -S "$REPO/app" -GNinja \
    -DBOARD="$BOARD" \
    -DZEPHYR_TOOLCHAIN_VARIANT=cross-compile \
    -DCROSS_COMPILE="$TOOLCHAIN/bin/csky-elfabiv2-" \
    -DZEPHYR_MODULES="$REPO" \
    -DZEPHYR_EXTRA_MODULES="$REPO" \
    "$@"
ninja -C "$REPO/build" "$@"
