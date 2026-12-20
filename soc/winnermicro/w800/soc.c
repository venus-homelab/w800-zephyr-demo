/*
 * W800 SoC 初始化（z_prep_c 调用，bss/data 就位后、z_cstart 前）
 * 序列照抄 rtt 项目 cpu_init.c 实机验证值。
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <kernel_internal.h>
#include <soc.h>

/* vector.S：RAM 向量表副本 */
extern uint32_t irq_vectors[];
extern uint32_t __vectors[];

/* 从 flash 向量表拷到 RAM 副本（256 字节 = 64 项 × 4）。
 * 注意：必须在 z_data_copy 之后调用（否则会被 data copy 覆盖，
 * 见 prep_c.c 注释）。 */
void z_w800_vectors_copy(void)
{
	uint32_t i;

	for (i = 0; i < 64u; i++) {
		irq_vectors[i] = __vectors[i];
	}
}

void z_w800_cpu_core_init(void)
{
	uint32_t irq_stack_top =
		(uint32_t)z_interrupt_stacks + CONFIG_ISR_STACK_SIZE;

	/* VBR → RAM 向量表副本（XIP flash 向量表读延迟大，rtt 结论） */
	__asm__ volatile("mtcr %0, vbr" : : "r"(irq_vectors));

	/* 独立中断/异常栈指针 */
	__asm__ volatile("mtcr %0, cr<15, 1>" : : "r"(irq_stack_top));

	/* CHR 按官方 FreeRTOS cpu_init.c 序列（wm_iot_sdk
	 * components/xt804/src/cpu_init.c）：先 ISE 再 IAE。
	 *  ISE bit14 = 独立中断栈（配合上面的 Int_SP）；官方语义：
	 *  异常进入时硬件自动切到 Int_SP 栈。
	 *  IAE bit4 = 全局中断允许——不置位则 TSPEND/tick 全不响
	 *  （rtt full 版曾缺这个，是所有中断不响的根因）。
	 * 先设 TSPR=0xFF 再设 IAE（官方顺序）。 */
	{
		uint32_t chr;

		__asm__ volatile("mfcr %0, cr<31, 0>" : "=r"(chr));
		chr |= (1u << 14);		/* ISE */
		__asm__ volatile("mtcr %0, cr<31, 0>" : : "r"(chr));
		Z_CSKY_VIC_TSPR = 0xFFu;
		chr |= (1u << 4);		/* IAE */
		__asm__ volatile("mtcr %0, cr<31, 0>" : : "r"(chr));
	}

	/* VIC：清 active 与 pending（官方：IABR[0]=0、ICPR[0]=0xFFFFFFFF），
	 * 另清 bootloader 遗留的 IRQ 使能位（ISER=a20003fe）。 */
	Z_CSKY_VIC_ICER = 0xFFFFFFFFu;
	Z_CSKY_VIC_IABR = 0u;
	Z_CSKY_VIC_ICPR = 0xFFFFFFFFu;

	/* VIC：清 bootloader 遗留的外设 IRQ 使能与 pending（ISER=a20003fe
	 * 是 bootloader 留下的——IE 一开残留 IRQ 立即触发，派发到未连接的
	 * spurious 会直接 fatal）。rtt 用空壳 IRQ_Handler 容忍了它们，
	 * Zephyr 走官方派发必须干净启动。TSPEND 是核心异常不受影响。 */
	Z_CSKY_VIC_ICER = 0xFFFFFFFFu;
	Z_CSKY_VIC_ICPR = 0xFFFFFFFFu;

	/* TSPEND 状态清零 */
	Z_CSKY_VIC_TSPEND_CLR = 0u;

	{
		extern void z_w800_bt_mark(char c);
		z_w800_bt_mark('I');
	}
}
