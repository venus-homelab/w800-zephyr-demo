/*
 * WinnerMicro W800 UART0 —— 寄存器级驱动（Zephyr serial driver API）
 *
 * 寄存器（rtt 项目 drv_uart.c 实机验证 + SDK wm_uart_reg_struct.h）：
 *   base 0x40010600：
 *   +0x00 line_ctrl / +0x0C fifo_ctrl / +0x14 int_mask / +0x18 int_src
 *   +0x1C fifo_status（TX count [5:0] / RX count [11:6]）
 *   +0x20 tx_data_window / +0x30 rx_data_window
 *
 * int_mask / int_src 位（SDK wm_uart_int_mask_t）：
 *   [0] txfifo_empty / [1] txfifo_trigger_level / [2] rxfifo_trigger_level /
 *   [3] rx_data_timeout / [6] frame_err / [7] parity_err / [8] rxfifo_over_err
 * ⚠️ int_mask 是「1=屏蔽、0=使能」（wm_ll_uart_enable_irq: int_mask &= ~mask）。
 * int_src 写回同样的值清中断（SDK: reg->int_src.val = intr_src）。
 *
 * UART0 时钟门控会被 bootloader 流程关掉，每次访问幂等置位
 * 0x40000E00 bit1，否则写入黑洞（rtt 实证）。
 * 波特率/格式由 bootloader 配好（115200 8N1），驱动不重配。
 *
 * 中断驱动（CONFIG_SERIAL_SUPPORT_INTERRUPT）：IRQ16 → vec 48，
 * 提供 Zephyr 官方 uart_irq_* API（shell INTERRUPT_DRIVEN 与 OTA 接收用）。
 */

#define DT_DRV_COMPAT winnermicro_w800_uart

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <soc.h>

LOG_MODULE_REGISTER(uart_w800, CONFIG_LOG_DEFAULT_LEVEL);

/* 寄存器偏移 */
#define W800_UART_LINE_CTRL 0x00u
#define W800_UART_FIFO_CTRL 0x0Cu
#define W800_UART_INT_MASK  0x14u
#define W800_UART_INT_SRC   0x18u
#define W800_UART_FIFO_STAT 0x1Cu
#define W800_UART_TX        0x20u
#define W800_UART_RX        0x30u

/* int_mask / int_src 位（1=屏蔽使能见上） */
#define W800_UART_IRQ_TX_EMPTY   BIT(0)
#define W800_UART_IRQ_TX_TRIG    BIT(1)
#define W800_UART_IRQ_RX_TRIG    BIT(2)
#define W800_UART_IRQ_RX_TIMEOUT BIT(3)
#define W800_UART_IRQ_FRAME_ERR  BIT(6)
#define W800_UART_IRQ_PARITY_ERR BIT(7)
#define W800_UART_IRQ_RX_OVER    BIT(8)

/* fifo_ctrl 位：rx 触发阈值在 [7:6] 之类（SDK wm_uart_fifo_ctrl_t）——查了
 * wm_ll_uart_set_rxfifo_trigger_level: reg->fifo_ctrl.rxfifo_trigger_level */
#define W800_UART_FIFO_RX_TRIG_SHIFT 6
#define W800_UART_FIFO_RX_TRIG_MASK  (3u << W800_UART_FIFO_RX_TRIG_SHIFT)

/* GPIOB 引脚复用（SDK device_table: UART0 TX=GPIO35, RX=GPIO36, 均 FUN1）
 * GPIOB base 0x40011400：af_sel@+0x10 / sf_s1@+0x14 / af_s0@+0x18 /
 * pull_en@+0x0C / dn_ena@+0x1C */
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

struct uart_w800_data {
#ifdef CONFIG_SERIAL_SUPPORT_INTERRUPT
	uart_irq_callback_user_data_t cb;
	void *cb_data;
	uint8_t rx_ready;
#endif
};

/* 每次访问幂等置位门控（rtt 实证：bootloader 会关掉它） */
static ALWAYS_INLINE void uart_w800_clk_gate(void)
{
	W800_CLK_EN_REG |= W800_CLK_UART0;
}

static void uart_w800_pinmux_init(void)
{
	uint32_t rx_pin = (1u << 4);	/* GPIO36 = UART0_RX */

	W800_GPIOB_PULLEN &= ~W800_UART0_PINS;
	W800_GPIOB_DNENA &= ~W800_UART0_PINS;
	W800_GPIOB_SFS1 &= ~W800_UART0_PINS;
	W800_GPIOB_AFS0 &= ~W800_UART0_PINS;
	W800_GPIOB_AFSEL |= W800_UART0_PINS;
	W800_GPIOB_DIR &= ~rx_pin;
	W800_GPIOB_DATA_EN |= rx_pin;
}

/* 打开 line_ctrl 的 tx_en/rx_en（bit6/bit7） */
static void uart_w800_line_enable(uintptr_t base)
{
	volatile uint32_t *lc = (volatile uint32_t *)(base + W800_UART_LINE_CTRL);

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
	unsigned int key = irq_lock();
	while ((UART_TXFIFO_CNT(sys_read32(cfg->base + W800_UART_FIFO_STAT))
		>= 32u) && --guard) {
	}
	sys_write32((uint32_t)c, cfg->base + W800_UART_TX);
	irq_unlock(key);
}

#ifdef CONFIG_SERIAL_SUPPORT_INTERRUPT

static void uart_w800_isr(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	struct uart_w800_data *data = dev->data;
	uint32_t src;

	uart_w800_clk_gate();
	src = sys_read32(cfg->base + W800_UART_INT_SRC);
	if (src == 0u) {
		return;
	}
	/* 写回同样值清中断（SDK: reg->int_src.val = intr_src） */
	sys_write32(src, cfg->base + W800_UART_INT_SRC);

	if (src & (W800_UART_IRQ_RX_TRIG | W800_UART_IRQ_RX_TIMEOUT |
		   W800_UART_IRQ_RX_OVER | W800_UART_IRQ_FRAME_ERR |
		   W800_UART_IRQ_PARITY_ERR)) {
		data->rx_ready = 1;
	}

	if (data->cb != NULL) {
		data->cb(dev, data->cb_data);
	}
}

static void uart_w800_irq_rx_enable(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t mask;
	uint32_t fc;

	uart_w800_clk_gate();
	/* RX FIFO 触发阈值：0 = 1 字节触发（低延迟；OTA 收 64B 块需要） */
	fc = sys_read32(cfg->base + W800_UART_FIFO_CTRL);
	fc &= ~W800_UART_FIFO_RX_TRIG_MASK;
	sys_write32(fc, cfg->base + W800_UART_FIFO_CTRL);

	mask = sys_read32(cfg->base + W800_UART_INT_MASK);
	mask &= ~(W800_UART_IRQ_RX_TRIG | W800_UART_IRQ_RX_TIMEOUT);
	mask &= ~(W800_UART_IRQ_RX_OVER | W800_UART_IRQ_FRAME_ERR |
		  W800_UART_IRQ_PARITY_ERR);
	sys_write32(mask, cfg->base + W800_UART_INT_MASK);
}

static void uart_w800_irq_rx_disable(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t mask;

	mask = sys_read32(cfg->base + W800_UART_INT_MASK);
	mask |= (W800_UART_IRQ_RX_TRIG | W800_UART_IRQ_RX_TIMEOUT);
	mask |= (W800_UART_IRQ_RX_OVER | W800_UART_IRQ_FRAME_ERR |
		 W800_UART_IRQ_PARITY_ERR);
	sys_write32(mask, cfg->base + W800_UART_INT_MASK);
}

static void uart_w800_irq_tx_enable(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t mask;

	mask = sys_read32(cfg->base + W800_UART_INT_MASK);
	mask &= ~(W800_UART_IRQ_TX_EMPTY | W800_UART_IRQ_TX_TRIG);
	sys_write32(mask, cfg->base + W800_UART_INT_MASK);
}

static void uart_w800_irq_tx_disable(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t mask;

	mask = sys_read32(cfg->base + W800_UART_INT_MASK);
	mask |= (W800_UART_IRQ_TX_EMPTY | W800_UART_IRQ_TX_TRIG);
	sys_write32(mask, cfg->base + W800_UART_INT_MASK);
}

static int uart_w800_irq_rx_ready(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t stat = sys_read32(cfg->base + W800_UART_FIFO_STAT);

	return UART_RXFIFO_CNT(stat) > 0u;
}

static int uart_w800_irq_tx_ready(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t stat = sys_read32(cfg->base + W800_UART_FIFO_STAT);

	return UART_TXFIFO_CNT(stat) < 32u;
}

static int uart_w800_irq_tx_complete(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;
	uint32_t stat = sys_read32(cfg->base + W800_UART_FIFO_STAT);

	return UART_TXFIFO_CNT(stat) == 0u;
}

static int uart_w800_irq_is_pending(const struct device *dev)
{
	return uart_w800_irq_rx_ready(dev) || uart_w800_irq_tx_ready(dev);
}

static int uart_w800_irq_update(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 1;
}

static void uart_w800_irq_callback_set(const struct device *dev,
				       uart_irq_callback_user_data_t cb,
				       void *cb_data)
{
	struct uart_w800_data *data = dev->data;

	data->cb = cb;
	data->cb_data = cb_data;
}

#endif /* CONFIG_SERIAL_SUPPORT_INTERRUPT */

static const struct uart_driver_api uart_w800_api = {
	.poll_in = uart_w800_poll_in,
	.poll_out = uart_w800_poll_out,
#ifdef CONFIG_SERIAL_SUPPORT_INTERRUPT
	.irq_rx_enable = uart_w800_irq_rx_enable,
	.irq_rx_disable = uart_w800_irq_rx_disable,
	.irq_tx_enable = uart_w800_irq_tx_enable,
	.irq_tx_disable = uart_w800_irq_tx_disable,
	.irq_rx_ready = uart_w800_irq_rx_ready,
	.irq_tx_ready = uart_w800_irq_tx_ready,
	.irq_tx_complete = uart_w800_irq_tx_complete,
	.irq_is_pending = uart_w800_irq_is_pending,
	.irq_update = uart_w800_irq_update,
	.irq_callback_set = uart_w800_irq_callback_set,
#endif
};

static int uart_w800_init(const struct device *dev)
{
	const struct uart_w800_config *cfg = dev->config;

	uart_w800_pinmux_init();
	uart_w800_line_enable(cfg->base);

#ifdef CONFIG_SERIAL_SUPPORT_INTERRUPT
	{
		/* 默认屏蔽全部 UART 中断，等 irq_*_enable 再放开 */
		sys_write32(0xFFFFFFFFu, cfg->base + W800_UART_INT_MASK);
		IRQ_CONNECT(DT_INST_IRQN(0), 0, uart_w800_isr, DEVICE_DT_INST_GET(0), 0);
		irq_enable(DT_INST_IRQN(0));
	}
#endif
	return 0;
}

#define UART_W800_INIT(n)						\
	static struct uart_w800_data uart_w800_data_##n;		\
	static const struct uart_w800_config uart_w800_cfg_##n = {	\
		.base = DT_INST_REG_ADDR(n),				\
	};								\
	DEVICE_DT_INST_DEFINE(n, uart_w800_init, NULL,			\
			      &uart_w800_data_##n,			\
			      &uart_w800_cfg_##n,			\
			      PRE_KERNEL_1, CONFIG_SERIAL_INIT_PRIORITY,\
			      &uart_w800_api);

DT_INST_FOREACH_STATUS_OKAY(UART_W800_INIT)
