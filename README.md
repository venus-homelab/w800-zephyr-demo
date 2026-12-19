# W800-Zephyr-demo

WinnerMicro W800（HH-SLNPT10x，CK804EF 核）上的 Zephyr RTOS 移植 demo。

**范围（本期）**：CLI（Zephyr 官方 shell）+ LED。不做 WiFi。
**原则**：Zephyr 官方组件优先；驱动寄存器级、不链接 W800 SDK 库；
烧录链路自足（tools/ 内全套本地化，零 SDK 目录引用）。

姊妹项目 `~/homelab/w800-rtt-demo`（RT-Thread 移植）提供了全部经实机验证的
底层参数（VIC/CORET/UART0/GPIO 寄存器、向量表布局、上下文切换机制、
烧录链路），本项目的 arch 层以其为基准实现。

## 结构

```
app/                       应用（shell + led）
arch/csky/                 csky 架构层（out-of-tree）
soc/winnermicro/w800/      SoC 层
boards/winnermicro/        板级
drivers/                   寄存器级驱动（uart/gpio/timer/intc）
include/w800/              从 SDK 精简的寄存器头
vendor/zephyr/             Zephyr 官方源码（bootstrap 生成，不入库）
tools/                     打包/烧录（自足）
patches/                   vendor 版本锁定 + 必要补丁
```

## 快速上手

```shell
bash scripts/bootstrap-zephyr.sh        # 拉 vendor/zephyr（一次）
./scripts/build.sh                       # 构建
bash tools/pack-fls.sh                   # 打包 fls
python3 tools/flash-full.py              # 烧录（按一次 RESET）
```

详见 `AGENTS.md`（项目准则 + 硬件参数速查）与 `docs/`。
