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
	/* 诊断：强制开中断再打点（验证 IE 被谁关了） */
	__asm__ volatile("psrset ie");
	__asm__ volatile("psrset ee");
	/* 启动即打点：判断 probe 线程是否真的被调度起来（tick 是否在走） */
	z_w800_bt_mark('\r');
	z_w800_bt_mark('\n');
	z_w800_bt_mark('P');
	z_w800_bt_mark('R');
	z_w800_bt_mark('B');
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
		z_w800_bt_mark(' ');
		z_w800_bt_mark('k');
		{
			/* 测 k_sleep 是否返回：打 k 标记前先 sleep */
			int64_t t0 = k_uptime_get();

			z_w800_bt_hex((uint32_t)t0);
		}
		z_w800_bt_mark(' ');
		z_w800_bt_mark('i');
		{
			extern volatile uint32_t z_w800_tick_count;

			z_w800_bt_hex(z_w800_tick_count);
		}
		/* VIC 状态：ISER(使能)/IABR(活动)/CORET CSR */
		{
			volatile uint32_t *iser = (volatile uint32_t *)0xE000E100u;
			volatile uint32_t *ispr = (volatile uint32_t *)0xE000E200u;
			volatile uint32_t *csr = (volatile uint32_t *)0xE000E010u;
			uint32_t chr;

			z_w800_bt_mark(' ');
			z_w800_bt_mark('e');
			z_w800_bt_hex(*iser);
			z_w800_bt_mark(' ');
			z_w800_bt_mark('d');
			z_w800_bt_hex(*ispr);
			z_w800_bt_mark(' ');
			z_w800_bt_mark('s');
			z_w800_bt_hex(*csr);
			z_w800_bt_mark(' ');
			z_w800_bt_mark('h');
			__asm__ volatile("mfcr %0, cr<31, 0>" : "=r"(chr));
			z_w800_bt_hex(chr);
			{
				uint32_t psr;

				__asm__ volatile("mfcr %0, psr" : "=r"(psr));
				z_w800_bt_mark(' ');
				z_w800_bt_mark('p');
				z_w800_bt_hex(psr);
			}
			/* 忙等：probe 不让出 CPU，看 tick 是否增长（排除 idle 影响） */
			{
				extern volatile uint32_t z_w800_tick_count;
				volatile uint32_t t0 = z_w800_tick_count;
				uint32_t n = 0;

				while (z_w800_tick_count == t0 && n < 3000000u) {
					n++;
				}
				z_w800_bt_mark(' ');
				z_w800_bt_mark('w');
				z_w800_bt_hex(n);
				z_w800_bt_mark(' ');
				z_w800_bt_mark('y');
				z_w800_bt_hex(z_w800_tick_count);
			}
			{
				volatile uint32_t *iptr = (volatile uint32_t *)0xE000EC04u;
				volatile uint32_t *ipr = (volatile uint32_t *)0xE000E400u;
				uint32_t w;

				z_w800_bt_mark(' ');
				z_w800_bt_mark('r');
				z_w800_bt_hex(*iptr);
				/* IRQ25 优先级 = IPR[6] 的 byte1 */
				w = ipr[6];
				z_w800_bt_mark(' ');
				z_w800_bt_mark('g');
				z_w800_bt_hex(w);
			}
			{
				volatile uint32_t *cvr = (volatile uint32_t *)0xE000E018u;
				uint32_t a = *cvr, b;

				for (int k = 0; k < 20000; k++) {
					__asm__ volatile("nop");
				}
				b = *cvr;
				z_w800_bt_mark(' ');
				z_w800_bt_mark('c');
				z_w800_bt_hex(a);
				z_w800_bt_mark(' ');
				z_w800_bt_hex(b);
			}
		}
		k_sleep(K_MSEC(1000));
		z_w800_bt_mark('!');
	}
}

K_THREAD_DEFINE(probe_tid, 1024, probe_entry, NULL, NULL, NULL, 5, 0, 0);

int main(void)
{
	LOG_INF("W800 Zephyr demo (CLI + LED)");
	LOG_INF("chip: WinnerMicro W800 (CK804EF) | board: HH-SLNPT10x");
	return 0;
}
