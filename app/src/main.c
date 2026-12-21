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


/* 版本字符串（与 VERSION 文件 / img 头 ver 字段一致；build 时由 CMake 传入） */
#ifndef APP_VERSION
#define APP_VERSION "0.1.0"
#endif

static int cmd_version(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "W800 Zephyr demo v%s", APP_VERSION);
	return 0;
}

SHELL_CMD_ARG_REGISTER(version, NULL, "Show firmware version", cmd_version, 1, 0);

int main(void)
{
	LOG_INF("W800 Zephyr demo (CLI + LED)");
	LOG_INF("chip: WinnerMicro W800 (CK804EF) | board: HH-SLNPT10x");
	LOG_INF("shell commands: led_on / led_off / led_toggle / version");
	return 0;
}
