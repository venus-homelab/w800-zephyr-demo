/*
 * WinnerMicro W800 CORET 系统时钟（CK804 核内定时器）
 *
 * 寄存器（rtt 项目 board.c 实机验证）：
 *   CSR 0xE000E010：bit0 ENABLE / bit1 TICKINT / bit2 CLKSOURCE
 *   RVR 0xE000E014：重装值
 *   CVR 0xE000E018：当前值（24 位递减）；**读 CSR 即清中断标志**
 * CPU 240MHz（bootloader PLL）。
 * 三步初始化（rtt 实证顺序）：RVR → CVR=0（清 bootloader 残留计数）→
 * CSR=CLKSOURCE|TICKINT|ENABLE。
 */

#include <zephyr/init.h>
#include <zephyr/drivers/timer/system_timer.h>
#include <zephyr/irq.h>
#include <zephyr/sys_clock.h>
#include <soc.h>

#define CORET_CSR (*(volatile uint32_t *)0xE000E010u)
#define CORET_RVR (*(volatile uint32_t *)0xE000E014u)
#define CORET_CVR (*(volatile uint32_t *)0xE000E018u)

#define CORET_CSR_CLKSOURCE BIT(2)
#define CORET_CSR_TICKINT   BIT(1)
#define CORET_CSR_ENABLE    BIT(0)

#define IRQ_CORET 25	/* VIC 线 25（rtt 实证，向量 57） */

#define CYC_PER_TICK ((uint32_t)(sys_clock_hw_cycles_per_sec() / \
				 CONFIG_SYS_CLOCK_TICKS_PER_SEC))

static void coret_isr(const void *arg)
{
	ARG_UNUSED(arg);

	{
		extern void z_w800_bt_mark(char c);
		z_w800_bt_mark('T');	/* timer ISR 被调用 */
	}

	/* 读 CSR 即清中断标志（rtt 实证） */
	(void)CORET_CSR;

	sys_clock_announce(1);

	{
		extern void z_w800_bt_mark(char c);
		z_w800_bt_mark('U');	/* sys_clock_announce 返回 */
	}
}

void sys_clock_set_timeout(int32_t ticks, bool idle)
{
	ARG_UNUSED(ticks);
	ARG_UNUSED(idle);
	/* CONFIG_TICKLESS_KERNEL=n：周期 tick，无需设置 */
}

uint32_t sys_clock_elapsed(void)
{
	return 0;
}

uint32_t sys_clock_cycle_get_32(void)
{
	/* 递减计数器转递增（无符号回绕语义） */
	return CYC_PER_TICK - (CORET_CVR % CYC_PER_TICK);
}

static int sys_clock_driver_init(void)
{
	IRQ_CONNECT(IRQ_CORET, 0, coret_isr, NULL, 0);
	arch_irq_enable(IRQ_CORET);	/* VIC ISER bit25（rtt board.c 同款） */

	CORET_RVR = CYC_PER_TICK - 1u;
	CORET_CVR = 0u;
	CORET_CSR = CORET_CSR_CLKSOURCE | CORET_CSR_TICKINT |
		    CORET_CSR_ENABLE;
	return 0;
}

SYS_INIT(sys_clock_driver_init, PRE_KERNEL_2,
	 CONFIG_SYSTEM_CLOCK_INIT_PRIORITY);
