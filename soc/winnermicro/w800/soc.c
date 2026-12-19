/*
 * W800 SoC 初始化（z_prep_c 调用，bss/data 就位后、z_cstart 前）
 * 序列照抄 rtt 项目 cpu_init.c 实机验证值。
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <kernel_internal.h>
#include <soc.h>

/* vector.S：RAM 向量表副本（reset.S 已从 flash 拷入） */
extern uint32_t irq_vectors[];

void z_w800_cpu_core_init(void)
{
	uint32_t irq_stack_top =
		(uint32_t)z_interrupt_stacks + CONFIG_ISR_STACK_SIZE;

	/* VBR → RAM 向量表副本（XIP flash 向量表读延迟大，rtt 结论） */
	__asm__ volatile("mtcr %0, vbr" : : "r"(irq_vectors));

	/* 独立中断/异常栈指针（CHR.ISE 不启用时不生效，留作兜底：
	 * 万一哪段代码开了 ISE，异常不至于踩线程栈） */
	__asm__ volatile("mtcr %0, cr<15, 1>" : : "r"(irq_stack_top));

	/* VIC：TSPEND 设为最低优先级（rtt A/B 实证 0xFF） */
	Z_CSKY_VIC_TSPR = 0xFFu;
}
