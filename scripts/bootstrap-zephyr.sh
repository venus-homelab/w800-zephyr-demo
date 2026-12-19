#!/bin/bash
# bootstrap-zephyr.sh —— 重建 vendor/zephyr（官方源码，不入库）
#
# 版本与补丁规则见 patches/UPSTREAM.md。换机器执行一次即可。
# 可用环境变量覆盖：ZEPHYR_TAG（默认 v3.7.0）
set -e
REPO=$(cd "$(dirname "$0")/.." && pwd)
ZEPHYR_TAG=${ZEPHYR_TAG:-v3.7.0}
DEST="$REPO/vendor/zephyr"
UP="https://github.com/zephyrproject-rtos/zephyr.git"

# homelab 网络惯例：代理可达则走代理（GitHub）
if [ -z "${https_proxy}" ] && curl -s --max-time 3 -o /dev/null http://127.0.0.1:8118; then
    export https_proxy=http://127.0.0.1:8118 http_proxy=http://127.0.0.1:8118
fi

if [ -d "$DEST/.git" ]; then
    echo "[bootstrap] $DEST 已存在，跳过（重装请先删除）"
    exit 0
fi

mkdir -p "$REPO/vendor"
echo "[bootstrap] clone zephyr $ZEPHYR_TAG ..."
git clone --depth 1 --branch "$ZEPHYR_TAG" "$UP" "$DEST"
git -C "$DEST" describe --tags --always
echo "[bootstrap] done"
