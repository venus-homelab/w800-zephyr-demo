/*
 * WinnerMicro W800 UART0 —— 寄存器级驱动（Zephyr serial driver API）
 *
 * 寄存器（rtt 项目 drv_uart.c 实机验证）：
 *   base 0x40010600：
 *   +0x00 line_ctrl / +0x0C fifo_ctrl / +0x14 int_mask / +0x18 int_src
 *   +0x1C fifo_status（TX count [5:0] / RX count [11:6]）
 *   +0x20 tx_data_window / +0x30 rx_data_window
 *
 * UART0 时钟门控会被 bootloader 流程关掉，每次访问幂等置位
 * 0x40000E00 bit1，否则写入黑洞（rtt 实证）。
 * 波特率/格式由 bootloader 配好（115200 8N1），驱动不重配。
 * 第一版只做 poll（shell 用轮询模式，CONFIG_SHELL_BACKEND_SERIAL_
 * INTERRUPT_DRIVEN=n），IRQ16 接线后续按需加。
 */

#define DT_DRV_COMPAT winnermicro_w800_uart

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <soc.h>

/* 寄存器偏移 */
#define W800_UART_FIFO_STAT 0x1Cu
#define W800_UART_TX        0x20u
#define W800_UART_RX        0x30u

#define UART_TXFIFO_CNT(s) ((s) & 0x3Fu)
#define UART_RXFIFO_CNT(s) (((s) >> 6) & 0x3Fu)

struct uart_w800_config {
	uintptr_t base;
};

/* 每次访问幂等置位门控（rtt 实证：bootloader 会关掉它） */
static ALWAYS_INLINE void uart_w800_clk_gate(void)
{
	W800_CLK_EN_REG |= W800_CLK_UART0;
}

static int uart_w800_poll_in(const struct device *dev, unsigned char *c)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t stat;

	uart_w800_clk_gate();
	stat = sys_read32(cfg->base + W800_UART_FIFO_STAT);
	if (UART_RXFIFO_CNT(stat) == 0u) {
		return -1;
	}
	*c = (unsigned char)(sys_read32(cfg->base + W800_UART_RX) & 0xFFu);
	return 0;
}

static void uart_w800_poll_out(const struct device *dev, unsigned char c)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t guard = 20000u;

	uart_w800_clk_gate();
	/* 关中断短等待防总线错（rtt 经验），guard 耗尽丢字符不挂死 */
	unsigned int key = irq_lock();
	while ((UART_TXFIFO_CNT(sys_read32(cfg->base + W800_UART_FIFO_STAT))
		>= 32u) && --guard) {
	}
	sys_write32((uint32_t)c, cfg->base + W800_UART_TX);
	irq_unlock(key);
}

static const struct uart_driver_api uart_w800_api = {
	.poll_in = uart_w800_poll_in,
	.poll_out = uart_w800_poll_out,
};

#define UART_W800_INIT(n)						\
	static const struct uart_w800_config uart_w800_cfg_##n = {	\
		.base = DT_INST_REG_ADDR(n),				\
	};								\
	DEVICE_DT_INST_DEFINE(n, NULL, NULL, NULL, &uart_w800_cfg_##n,	\
			      PRE_KERNEL_1, CONFIG_SERIAL_INIT_PRIORITY,\
			      &uart_w800_api);

DT_INST_FOREACH_STATUS_OKAY(UART_W800_INIT)
