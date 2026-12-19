/*
 * CSKY VIC 中断管理
 */

#include <zephyr/kernel.h>
#include <zephyr/arch/csky/arch.h>
#include <kswap.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(os, CONFIG_KERNEL_LOG_LEVEL);

/* ISER 写 1 使能、读回语义未在 rtt 项目验证，用软件备份兜底 */
static uint32_t vic_enabled_mask;

FUNC_NORETURN void z_irq_spurious(const void *unused)
{
	ARG_UNUSED(unused);

	LOG_ERR("Spurious interrupt! IABR=0x%08x", Z_CSKY_VIC_IABR);
	z_csky_fatal_error(K_ERR_SPURIOUS_IRQ, NULL);
}

void arch_irq_enable(unsigned int irq)
{
	unsigned int key = irq_lock();

	vic_enabled_mask |= BIT(irq);
	Z_CSKY_VIC_ISER = BIT(irq);

	irq_unlock(key);
}

void arch_irq_disable(unsigned int irq)
{
	unsigned int key = irq_lock();

	vic_enabled_mask &= ~BIT(irq);
	Z_CSKY_VIC_ICER = BIT(irq);

	irq_unlock(key);
}

int arch_irq_is_enabled(unsigned int irq)
{
	return (vic_enabled_mask & BIT(irq)) != 0U;
}

/*
 * IRQ 公共派发（isr.S 调用，跑在 IRQ 栈）：
 * iabr 为 VIC 活动位快照，取最低位派发 _sw_isr_table。
 */
void z_csky_enter_irq(uint32_t iabr)
{
	_current_cpu->nested++;

#ifdef CONFIG_IRQ_OFFLOAD
	z_irq_do_offload();
#endif

	while (iabr != 0U) {
		unsigned int index = find_lsb_set(iabr) - 1;
		struct _isr_table_entry *ite;

		iabr &= ~BIT(index);

		ite = &_sw_isr_table[index];
		ite->isr(ite->arg);
	}

	_current_cpu->nested--;

	if (IS_ENABLED(CONFIG_STACK_SENTINEL)) {
		z_check_stack_sentinel();
	}
}

#ifdef CONFIG_DYNAMIC_INTERRUPTS
int arch_irq_connect_dynamic(unsigned int irq, unsigned int priority,
			     void (*routine)(const void *parameter),
			     const void *parameter, uint32_t flags)
{
	ARG_UNUSED(flags);
	ARG_UNUSED(priority);

	z_isr_install(irq, routine, parameter);
	return irq;
}
#endif /* CONFIG_DYNAMIC_INTERRUPTS */
