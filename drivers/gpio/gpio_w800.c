/*
 * WinnerMicro W800 GPIO —— 寄存器级驱动（Zephyr gpio driver API）
 *
 * 端口寄存器（rtt 项目 main.c led_gpio_init 实机验证）：
 *   base（GPIOA=0x40011000，GPIOB=0x40011400）：
 *   +0x00 data     读写电平（写 1 = 高）
 *   +0x04 data_en  数据窗口使能（写 1 才能驱动/读回真实电平）
 *   +0x08 dir      方向（1 = 输出）
 *   +0x10 af_sel   复用选择（清位 = GPIO 功能）
 *
 * 初始化三件套：af_sel 清位 + dir + data_en（rtt 教训：缺任一
 * 锁存能写能读但物理脚不驱动）。
 */

#define DT_DRV_COMPAT winnermicro_w800_gpio

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <soc.h>

#define W800_GPIO_DATA    0x00u
#define W800_GPIO_DATA_EN 0x04u
#define W800_GPIO_DIR     0x08u
#define W800_GPIO_AF_SEL  0x10u

struct gpio_w800_config {
	/* gpio_config 必须在首位 */
	struct gpio_driver_config common;
	uintptr_t base;
};

struct gpio_w800_data {
	struct gpio_driver_data common;
};

static int gpio_w800_pin_configure(const struct device *port, gpio_pin_t pin,
				   gpio_flags_t flags)
{
	const struct gpio_w800_config *cfg = port->config;
	uint32_t bit = BIT(pin);
	uint32_t dir = sys_read32(cfg->base + W800_GPIO_DIR);
	uint32_t af = sys_read32(cfg->base + W800_GPIO_AF_SEL);

	if ((flags & GPIO_OPEN_DRAIN) != 0 || (flags & GPIO_OPEN_SOURCE) != 0) {
		return -ENOTSUP;
	}

	/* 关复用（GPIO 功能） */
	af &= ~bit;
	sys_write32(af, cfg->base + W800_GPIO_AF_SEL);

	/* data_en：任何方向都置位（驱动/读回窗口） */
	sys_set_bits(cfg->base + W800_GPIO_DATA_EN, bit);

	if ((flags & GPIO_OUTPUT) != 0) {
		if ((flags & GPIO_OUTPUT_INIT_LOW) != 0) {
			sys_clear_bits(cfg->base + W800_GPIO_DATA, bit);
		} else if ((flags & GPIO_OUTPUT_INIT_HIGH) != 0) {
			sys_set_bits(cfg->base + W800_GPIO_DATA, bit);
		}
		if ((flags & GPIO_OUTPUT_INIT_LOGICAL) != 0 &&
		    (flags & GPIO_ACTIVE_LOW) != 0) {
			/* 逻辑初值在 active-low 下翻转（core 层已处理 flags，
			 * 这里不再二次翻转） */
		}
		dir |= bit;
	} else if ((flags & GPIO_INPUT) != 0) {
		dir &= ~bit;
	} else if (flags == GPIO_DISCONNECTED) {
		dir &= ~bit;
	}

	sys_write32(dir, cfg->base + W800_GPIO_DIR);
	return 0;
}

static int gpio_w800_port_get_raw(const struct device *port,
				  gpio_port_value_t *value)
{
	const struct gpio_w800_config *cfg = port->config;

	*value = sys_read32(cfg->base + W800_GPIO_DATA);
	return 0;
}

static int gpio_w800_port_set_masked_raw(const struct device *port,
					 gpio_port_pins_t mask,
					 gpio_port_value_t value)
{
	const struct gpio_w800_config *cfg = port->config;
	uint32_t data = sys_read32(cfg->base + W800_GPIO_DATA);

	data = (data & ~mask) | (value & mask);
	sys_write32(data, cfg->base + W800_GPIO_DATA);
	return 0;
}

static int gpio_w800_port_set_bits_raw(const struct device *port,
				       gpio_port_pins_t pins)
{
	const struct gpio_w800_config *cfg = port->config;

	sys_set_bits(cfg->base + W800_GPIO_DATA, pins);
	return 0;
}

static int gpio_w800_port_clear_bits_raw(const struct device *port,
					 gpio_port_pins_t pins)
{
	const struct gpio_w800_config *cfg = port->config;

	sys_clear_bits(cfg->base + W800_GPIO_DATA, pins);
	return 0;
}

static int gpio_w800_port_toggle_bits(const struct device *port,
				      gpio_port_pins_t pins)
{
	const struct gpio_w800_config *cfg = port->config;
	uint32_t data = sys_read32(cfg->base + W800_GPIO_DATA);

	data ^= pins;
	sys_write32(data, cfg->base + W800_GPIO_DATA);
	return 0;
}

static const struct gpio_driver_api gpio_w800_api = {
	.pin_configure = gpio_w800_pin_configure,
	.port_get_raw = gpio_w800_port_get_raw,
	.port_set_masked_raw = gpio_w800_port_set_masked_raw,
	.port_set_bits_raw = gpio_w800_port_set_bits_raw,
	.port_clear_bits_raw = gpio_w800_port_clear_bits_raw,
	.port_toggle_bits = gpio_w800_port_toggle_bits,
};

#define GPIO_W800_INIT(n)						\
	static const struct gpio_w800_config gpio_w800_cfg_##n = {	\
		.common = {						\
			/* gcc6.3 折不动 GPIO_PORT_PIN_MASK_FROM_DT_INST 的
			 * reserved-ranges 展开，用简单版（无 reserved ranges） */ \
			.port_pin_mask =				\
				GPIO_PORT_PIN_MASK_FROM_NGPIOS(\
					16),	\
		},							\
		.base = DT_INST_REG_ADDR(n),				\
	};								\
	static struct gpio_w800_data gpio_w800_data_##n;		\
	DEVICE_DT_INST_DEFINE(n, NULL, NULL, &gpio_w800_data_##n,	\
			      &gpio_w800_cfg_##n, PRE_KERNEL_1,	\
			      CONFIG_GPIO_INIT_PRIORITY, &gpio_w800_api);

DT_INST_FOREACH_STATUS_OKAY(GPIO_W800_INIT)
