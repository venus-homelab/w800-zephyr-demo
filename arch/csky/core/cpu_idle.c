/*
 * CSKY idle（wait 指令：中断唤醒，rtt 项目 SDK 头验证指令存在）
 */

#include <zephyr/irq.h>
#include <zephyr/tracing/tracing.h>

static ALWAYS_INLINE void csky_idle(unsigned int key)
{
	sys_trace_idle();

	/* 开中断后 wait；唤醒即响应中断 */
	arch_irq_unlock(key);

	__asm__ volatile("wait");
}

void arch_cpu_idle(void)
{
	csky_idle(arch_irq_lock());
}

void arch_cpu_atomic_idle(unsigned int key)
{
	csky_idle(key);
}
