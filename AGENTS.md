# W800-Zephyr-demo 项目准则

> WinnerMicro W800（HH-SLNPT10x 模组，CK804EF 核）上的 Zephyr RTOS 移植。
> 姊妹项目：`~/homelab/w800-rtt-demo`（RT-Thread 移植，底层参数全部经实机验证）。

## 硬规矩（用户 2026-12-19 明确）

1. **不引用 SDK 文件夹**：烧录链路全套（flash.py 传输实现、bin2img.py、
   bootloader.img、partition_table.img、串口烧录脚本）已复制进 `tools/`，
   脚本一律引用本仓库本地副本，禁止 `WM_IOT_SDK` 类环境变量指向外部 SDK。
2. **驱动寄存器级、不链接 SDK 库**：需要的寄存器定义精简后复制进
   `include/w800/`，绝不链接 `libwm_*.a` blob（rtt 项目 WiFi 不稳的教训）。
3. **Zephyr 官方组件优先**：CLI 用官方 shell 子系统、日志用 log 子系统、
   LED/串口走 device model + 官方 driver API（devicetree 绑定）。
   自研面只限两处：`arch/csky`（架构移植层）+ 寄存器级驱动实现。
   rtt 项目没走 finsh 官方命令的教训，本项目不重犯。

## 硬件/底层速查（全部来自 w800-rtt-demo 实机验证）

| 项 | 值 |
| --- | --- |
| CPU | CK804EF（csky abiv2，小端，硬件浮点 fr0-fr15），240MHz（bootloader PLL） |
| 工具链 | csky-elfabiv2-gcc 6.3.0（T-HEAD V3.10.29 minilibc），`~/homelab/tmp/csky-tools/bin` |
| 内存 | XIP flash 0x0800f400 起（app 区）；SRAM 0x20000000 起 288KB（0x48000） |
| 向量表 | 64 项 × 4B；VBR 指向 RAM 副本（.vdata）；0=Reset、22=TSPEND、48=UART0(IRQ16)、57=CORET(IRQ25) |
| VIC | 0xE000E100 起：ISER+0x00/ICER+0x04/ISPR+0x100/IABR+0x200/TSPR 0xE000EC10；CHR=cr<31,0>：ISE=bit14、IAE=bit4 |
| CORET | 0xE000E010 CSR / +0x14 RELOAD / +0x18 VAL；1ms tick=240000-1；CSR=0x4 CLKSOURCE，中断由 PSR.IE 控 |
| 上下文 | PSR 初始 0x80000200（S+MM）；线程 PSR 0x80000340；切换走 TSPEND 机制（0xE000EC08 置 bit0 触发，向量 22） |
| UART0 | base 0x40010600：+0x00 line_ctrl / +0x0C fifo_ctrl / +0x14 int_mask / +0x18 int_src / +0x1C fifo_status(TX[5:0]/RX[11:6]) / +0x20 TX / +0x30 RX；时钟门控 0x40000E00 bit1（每次访问幂等置位）；115200 8N1 由 bootloader 配好 |
| LED | GPIOB base 0x40011400：data=+0x00 / data_en=+0x04 / dir=+0x08 / af_sel=+0x10；PB8=bit8；初始化三件套=关 af_sel 复用+dir 输出+data_en 使能；**低电平点亮** |
| 堆栈 | RTT 版经验：独立 IRQ 栈 8KB（ISR 深链溢出教训）；主堆 __bss_end__~0x20028000 |

## 构建 / 打包 / 烧录 / 验证

**规矩（用户 2026-12-21 明确，之前反复违规）**：
1. **打包与烧录必须分 2 步**，不要串在一条命令里——防止打包失败后烧录照跑把坏包写进设备。
2. **烧录前在对话里直接提示**「请长按 RESET 3 秒以上再松手」（直接文字，不要用提问卡片）。
3. **要从启动抓日志，烧录后再提示**「短按一次 RESET」再开抓——正常烧录结束会自动复位，
   抓系列脚本来不及抓启动输出。
4. 一次只做一步：构建 → 确认产物（看 `build/zephyr/zephyr.elf` 的 mtime，防止 build
   失败但 pack 用旧 bin）→ 打包 → 提示复位 → 烧录 → 提示短按 RESET → 抓日志。

```shell
# 1) 构建（vendor/zephyr 由 scripts/bootstrap-zephyr.sh 生成，不入库）
./scripts/build.sh                       # west-less: cmake 直接构建 app
ls -la build/zephyr/zephyr.elf           # 看 mtime 确认是新的
# 2) 打包（零 SDK 引用，tools/ 全自足）
bash tools/pack-fls.sh                   # zephyr.bin → zephyr.img → zephyr.fls
# 3) 烧录（单独一步；先在对话里提示：请长按 RESET 3 秒以上再松手）
python3 tools/flash-full.py build/zephyr/zephyr.fls
# 4) 要抓启动日志：提示「短按一次 RESET」后再开串口读
```

## 工程结构

```
app/          Zephyr 应用（shell + led）
arch/csky/    csky 架构层（上下文切换/中断/prep_c）
soc/winnermicro/w800/   SoC 层（Kconfig/内存/中断/启动）
boards/winnermicro/     板级定义
drivers/      寄存器级驱动（uart/gpio/timer/intc，走官方 driver API）
include/w800/ 从 SDK 精简的寄存器头
vendor/zephyr Zephyr 官方源码（bootstrap 生成，不入库；见 patches/UPSTREAM.md）
tools/        烧录链路（自足，flash.py/bin2img.py 来自 WM_IoT_SDK，Apache-2.0）
```

## 脱敏规矩

要提交的文档一律不带内网 IP/SSID/密码/串口号等私密信息（用 `<device>` 占位）。
