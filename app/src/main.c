/*
 * W800 Zephyr demo：shell(CLI) + LED(PB8)
 * 原则：Zephyr 官方组件（shell 子系统 + gpio dt API + log）
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/shell/shell.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(app, CONFIG_LOG_DEFAULT_LEVEL);

static const struct gpio_dt_spec led =
	GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

/* blink 线程开关（shell 命令控制） */
static atomic_t blink_enabled = ATOMIC_INIT(1);

static void blink_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	if (!gpio_is_ready_dt(&led)) {
		LOG_ERR("led device not ready");
		return;
	}
	if (gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE) < 0) {
		LOG_ERR("led configure failed");
		return;
	}

	/* 开机自检 3 闪（对齐 rtt 项目惯例，证明 LED 本身是好的） */
	for (int i = 0; i < 3; i++) {
		gpio_pin_set_dt(&led, 1);
		k_sleep(K_MSEC(300));
		gpio_pin_set_dt(&led, 0);
		k_sleep(K_MSEC(300));
	}

	while (1) {
		if (atomic_get(&blink_enabled)) {
			gpio_pin_toggle_dt(&led);
		}
		k_sleep(K_MSEC(500));
	}
}

K_THREAD_DEFINE(blink_tid, 1024, blink_entry, NULL, NULL, NULL, 7, 0, 0);

static int cmd_led_on(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	atomic_set(&blink_enabled, 0);
	return gpio_pin_set_dt(&led, 1);
}

static int cmd_led_off(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	atomic_set(&blink_enabled, 0);
	return gpio_pin_set_dt(&led, 0);
}

static int cmd_led_toggle(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	atomic_set(&blink_enabled, 0);
	return gpio_pin_toggle_dt(&led);
}

static int cmd_led_blink(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	atomic_set(&blink_enabled, 1);
	return 0;
}

SHELL_CMD_ARG_REGISTER(led_on, NULL, "LED on", cmd_led_on, 1, 0);
SHELL_CMD_ARG_REGISTER(led_off, NULL, "LED off", cmd_led_off, 1, 0);
SHELL_CMD_ARG_REGISTER(led_toggle, NULL, "LED toggle", cmd_led_toggle, 1, 0);
SHELL_CMD_ARG_REGISTER(led_blink, NULL, "LED blink 500ms",
		       cmd_led_blink, 1, 0);

int main(void)
{
	LOG_INF("W800 Zephyr demo (CLI + LED)");
	LOG_INF("chip: WinnerMicro W800 (CK804EF) | board: HH-SLNPT10x");
	return 0;
}
