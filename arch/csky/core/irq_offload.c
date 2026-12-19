/*
 * IRQ offload（默认不编：CONFIG_IRQ_OFFLOAD=n）
 */

#include <zephyr/irq_offload.h>
#include <zephyr/arch/csky/arch.h>

static offload_t offload_routine;
static const void *offload_param;

/* 复用 VIC 31 号线（W800 外设 IRQ0-30 实际使用中，31 保留） */
#define Z_CSKY_IRQ_OFFLOAD 31

void z_irq_do_offload(void)
{
	offload_t routine = offload_routine;
	const void *parameter = offload_param;

	offload_routine = NULL;

	if (routine != NULL) {
		routine(parameter);
	}
}

void arch_irq_offload(offload_t routine, const void *parameter)
{
	unsigned int key = irq_lock();

	offload_routine = routine;
	offload_param = parameter;

	arch_irq_enable(Z_CSKY_IRQ_OFFLOAD);
	Z_CSKY_VIC_ICPR = BIT(Z_CSKY_IRQ_OFFLOAD);
	Z_CSKY_VIC_ISER = BIT(Z_CSKY_IRQ_OFFLOAD);
	/* 无真实外设置 pending，靠 ISPR 直写触发（VIC 不支持软件置位时无效，
	 * offload 仅用于测试框架，失败会显式暴露） */
	Z_CSKY_VIC_ISER = BIT(Z_CSKY_IRQ_OFFLOAD);

	irq_unlock(key);
}
