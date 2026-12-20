/*
 * W800 Zephyr demo：shell(CLI) + LED(PB8)
 * 原则：Zephyr 官方组件（shell 子系统 + gpio dt API + log）
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/shell/shell.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(app, CONFIG_LOG_DEFAULT_LEVEL);

static const struct gpio_dt_spec led =
	GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

/* 开机初始化 LED（灭 = active low 的 inactive），之后由 shell 控制 */
static int led_init(void)
{
	if (!gpio_is_ready_dt(&led)) {
		LOG_ERR("led device not ready");
		return -ENODEV;
	}
	/* 先设初始电平为灭，再配置为输出（避免上电瞬态亮） */
	if (gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE) < 0) {
		LOG_ERR("led configure failed");
		return -EIO;
	}
	return 0;
}

SYS_INIT(led_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

static int cmd_led_on(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return gpio_pin_set_dt(&led, 1);
}

static int cmd_led_off(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return gpio_pin_set_dt(&led, 0);
}

static int cmd_led_toggle(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return gpio_pin_toggle_dt(&led);
}

SHELL_CMD_ARG_REGISTER(led_on, NULL, "LED on", cmd_led_on, 1, 0);
SHELL_CMD_ARG_REGISTER(led_off, NULL, "LED off", cmd_led_off, 1, 0);
SHELL_CMD_ARG_REGISTER(led_toggle, NULL, "LED toggle", cmd_led_toggle, 1, 0);

/* 诊断线程：验证 k_sleep/tick + uart_poll_in 是否能收到字节 */
static void diag_entry(void *p1, void *p2, void *p3)
{
	const struct device *uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	if (!device_is_ready(uart)) {
		LOG_ERR("uart not ready");
		return;
	}
	while (1) {
		unsigned char c;
		int got = 0;

		/* 每 100ms 轮询一次 RX */
		while (uart_poll_in(uart, &c) == 0) {
			got++;
		}
		if (got) {
			/* 收到字节 → LED 亮一下 */
			gpio_pin_set_dt(&led, 1);
			k_sleep(K_MSEC(100));
			gpio_pin_set_dt(&led, 0);
		}
		k_sleep(K_MSEC(100));
	}
}

K_THREAD_DEFINE(diag_tid, 1024, diag_entry, NULL, NULL, NULL, 5, 0, 0);

int main(void)
{
	LOG_INF("W800 Zephyr demo (CLI + LED)");
	LOG_INF("chip: WinnerMicro W800 (CK804EF) | board: HH-SLNPT10x");
	return 0;
}
