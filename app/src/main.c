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

extern volatile uint32_t z_w800_pollin_calls;
static volatile uint32_t timer_ticks;

static void test_timer_cb(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	timer_ticks++;
}

static struct k_timer probe_timer;

static void probe_entry(void *p1, void *p2, void *p3)
{
	extern void z_w800_bt_mark(char c);
	extern void z_w800_bt_hex(unsigned int v);

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	k_timer_init(&probe_timer, test_timer_cb, NULL);
	k_timer_start(&probe_timer, K_MSEC(100), K_MSEC(100));
	while (1) {
		uint32_t fs = *(volatile uint32_t *)0x4001061Cu;

		z_w800_bt_mark('\r');
		z_w800_bt_mark('\n');
		z_w800_bt_mark('c');
		z_w800_bt_hex(z_w800_pollin_calls);
		z_w800_bt_mark(' ');
		z_w800_bt_hex(fs);
		z_w800_bt_mark(' ');
		z_w800_bt_mark('t');
		z_w800_bt_hex(timer_ticks);
		k_sleep(K_MSEC(1000));
	}
}

K_THREAD_DEFINE(probe_tid, 1024, probe_entry, NULL, NULL, NULL, 5, 0, 0);

int main(void)
{
	LOG_INF("W800 Zephyr demo (CLI + LED)");
	LOG_INF("chip: WinnerMicro W800 (CK804EF) | board: HH-SLNPT10x");
	return 0;
}
