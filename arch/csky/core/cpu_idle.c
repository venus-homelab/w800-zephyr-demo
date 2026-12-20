/*
 * CSKY idle
 *
 * ⚠️ 2026-12-20 实机实证：wait 指令在当前 CHR/VIC 配置下睡死（p12：
 * 两次 tick 完整走通后系统假死，第三次 tick 无法唤醒 wait 中的 CPU，
 * 30s 无任何输出）。rtt FreeRTOS 的 idle 同为空转。改用空转：
 * tick 打断 → ISR → rte 回来；抢占切换由 ISR 写 TSPEND 转发
 * （idle 永不返回也 OK，idle 本就常驻）。
 */

#include <zephyr/irq.h>
#include <zephyr/tracing/tracing.h>

static ALWAYS_INLINE void csky_idle(unsigned int key)
{
	sys_trace_idle();

	arch_irq_unlock(key);

	for (;;) {
		__asm__ volatile("nop");
	}
}

void arch_cpu_idle(void)
{
	csky_idle(arch_irq_lock());
}

void arch_cpu_atomic_idle(unsigned int key)
{
	csky_idle(key);
}
