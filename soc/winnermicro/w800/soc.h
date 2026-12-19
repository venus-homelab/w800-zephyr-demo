/*
 * W800 SoC 头（内存布局/外设基址速查，全部来自 rtt 项目实机验证）
 */

#ifndef ZEPHYR_SOC_WINNERMICRO_W800_SOC_H_
#define ZEPHYR_SOC_WINNERMICRO_W800_SOC_H_

/* CPU：CK804EF @ 240MHz（bootloader PLL 配好，固件不再动时钟） */

/* XIP flash app 区（bootloader 只认 app 区镜像） */
#define W800_XIP_BASE 0x0800f400u

/* SRAM 288KB */
#define W800_SRAM_BASE 0x20000000u
#define W800_SRAM_SIZE 0x48000u

/* UART0（115200 8N1 由 bootloader 配好） */
#define W800_UART0_BASE 0x40010600u

/* 外设时钟门控 */
#define W800_CLK_EN_REG (*(volatile uint32_t *)0x40000E00u)
#define W800_CLK_UART0  (1u << 1)

#include <zephyr/arch/csky/arch.h>

#endif /* ZEPHYR_SOC_WINNERMICRO_W800_SOC_H_ */
