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

/* GPIOB 引脚复用（SDK device_table: UART0 TX=GPIO35, RX=GPIO36, 均 FUN1）
 * GPIOB base 0x40011400：af_sel@+0x10 / sf_s1@+0x14 / af_s0@+0x18 /
 * pull_en@+0x0C / dn_ena@+0x1C
 * FUN1 序列（wm_hal_gpio_iomux_func_sel case FUN1）：
 *   enable_af(af_sel 置位) + set_af1(sf_s1=0, af_s0=0) + 关上下拉 */
#define W800_GPIOB_BASE 0x40011400u
#define W800_GPIOB_DATA_EN (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x04u))
#define W800_GPIOB_DIR    (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x08u))
#define W800_GPIOB_AFSEL  (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x10u))
#define W800_GPIOB_SFS1   (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x14u))
#define W800_GPIOB_AFS0   (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x18u))
#define W800_GPIOB_PULLEN (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x0Cu))
#define W800_GPIOB_DNENA  (*(volatile uint32_t *)(W800_GPIOB_BASE + 0x1Cu))
#define W800_UART0_PINS   ((1u << 3) | (1u << 4))	/* GPIO35(TX) GPIO36(RX) */

volatile uint32_t z_w800_pollin_calls;	/* 诊断：poll_in 被调用次数 */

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

/* 配 UART0 引脚复用：GPIO35/36 → FUN1（af_sel=1, sf_s1=0, af_s0=0）；
 * 不开着上下拉。bootloader 可能没配 RX（我们没 RX 数据），按
 * SDK device_table 的 fun1 补齐（wm_hal_gpio_iomux_func_sel 同款）。 */
static void uart_w800_pinmux_init(void)
{
	uint32_t rx_pin = (1u << 4);	/* GPIO36 = UART0_RX */

	W800_GPIOB_PULLEN &= ~W800_UART0_PINS;
	W800_GPIOB_DNENA &= ~W800_UART0_PINS;
	W800_GPIOB_SFS1 &= ~W800_UART0_PINS;
	W800_GPIOB_AFS0 &= ~W800_UART0_PINS;
	W800_GPIOB_AFSEL |= W800_UART0_PINS;
	/* RX 引脚设输入方向（dir=0）+ data_en（数据窗口）——SDK 的 iomux
	 * 没明确做这两步，但 dir=1（输出）会挡住 RX 输入。 */
	W800_GPIOB_DIR &= ~rx_pin;
	W800_GPIOB_DATA_EN |= rx_pin;
}

/* 打开 line_ctrl 的 tx_en/rx_en（bit6/bit7）——bootloader 只配了 TX，
 * RX 可能没使能。SDK line_ctrl: bit6=tx_en, bit7=rx_en。 */
static void uart_w800_line_enable(uintptr_t base)
{
	volatile uint32_t *lc = (volatile uint32_t *)(base + 0x00u);

	*lc |= (1u << 6) | (1u << 7);
}

static int uart_w800_poll_in(const struct device *dev, unsigned char *c)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t stat;

	uart_w800_clk_gate();
	z_w800_pollin_calls++;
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

static int uart_w800_init(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;

	uart_w800_pinmux_init();
	uart_w800_line_enable(cfg->base);
	return 0;
}

#define UART_W800_INIT(n)						\
	static const struct uart_w800_config uart_w800_cfg_##n = {	\
		.base = DT_INST_REG_ADDR(n),				\
	};								\
	DEVICE_DT_INST_DEFINE(n, uart_w800_init, NULL, NULL,		\
			      &uart_w800_cfg_##n,			\
			      PRE_KERNEL_1, CONFIG_SERIAL_INIT_PRIORITY,\
			      &uart_w800_api);

DT_INST_FOREACH_STATUS_OKAY(UART_W800_INIT)
