/*
 * CSKY idle（wait 指令：中断唤醒，rtt 项目 SDK 头验证指令存在）
 */

#include <zephyr/irq.h>
#include <zephyr/tracing/tracing.h>

static ALWAYS_INLINE void csky_idle(unsigned int key)
{
	sys_trace_idle();

	arch_irq_unlock(key);

	/* 2026-12-20 实机实证：wait 指令在当前 CHR/VIC 配置下睡死
	 * （p12：两次 tick 完整走通（TU1q4Ee×2，epsr=0x80000340/epc 合法
	 * 全对），随后系统假死——第三次 tick 无法唤醒 wait 中的 CPU，
	 * 30s 无任何输出。idle 特有行为只有 wait，rtt FreeRTOS idle
	 * 同为空转）。改空转：tick 打断 → ISR → rte 回来；抢占切换由
	 * ISR 写 TSPEND 转发（idle 永不返回也 OK，idle 本就常驻）。 */
	{
		/* 诊断：每 100000 圈打一次 idle 状态（PSR + tick 计数） */
		extern void z_w800_bt_mark(char c);
		extern void z_w800_bt_hex(unsigned int v);
		extern volatile uint32_t z_w800_tick_count;
		uint32_t n = 0, k = 0;
		uint32_t psr;

		for (;;) {
			__asm__ volatile("nop");
			if (++n >= 300000u) {
				n = 0;
				if (k == 0) {
					z_w800_bt_mark(' ');
					z_w800_bt_mark('I');
					z_w800_bt_mark('d');
					z_w800_bt_mark(' ');
					z_w800_bt_mark('z');
					z_w800_bt_hex(z_w800_tick_count);
					z_w800_bt_mark(' ');
					z_w800_bt_mark('u');
					__asm__ volatile("mfcr %0, psr" : "=r"(psr));
					z_w800_bt_hex(psr);
					k = 1;
				} else if (k < 3) {
					k++;
					z_w800_bt_mark(' ');
					z_w800_bt_mark('z');
					z_w800_bt_hex(z_w800_tick_count);
				}
			}
		}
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
