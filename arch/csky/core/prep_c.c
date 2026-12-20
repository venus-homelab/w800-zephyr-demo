/*
 * C 域初始化（对照 arch/mips/core/prep_c.c）：
 * bss/data 就位后、z_cstart 前，完成 csky 核心部件使能。
 */

#include <kernel_internal.h>
#include <zephyr/irq.h>
#include <zephyr/arch/csky/arch.h>

extern void z_w800_cpu_core_init(void);
extern void z_w800_bt_mark(char c);
extern void z_w800_led_mark(int n);

void z_prep_c(void)
{
	extern void z_w800_vectors_copy(void);

	z_bss_zero();
	z_data_copy();

	/* 关键：reset.S 在 z_data_copy 之前拷的 RAM 向量表会被 z_data_copy
	 * 覆盖（.vdata 在 .data 段内，flash 侧是全零占位）——必须在这里
	 * 重新拷贝一次，否则 VBR 指向的 RAM 副本是空的（TSPEND 不进）。 */
	z_w800_vectors_copy();

	/* SoC 层：VBR=RAM 向量表、IRQ 栈指针、CHR、VIC TSPR（rtt 验证序列） */
	z_w800_cpu_core_init();

	/* fault 重入计数清零（isr.S 阈值 2：同 boot 内第 2 次 fault →
	 * LED 循环防线）。每 boot 清 = 不受上轮 SRAM 残留干扰 */
	*(volatile uint32_t *)0x20007FC0u = 0;

	z_w800_bt_mark('C');
	z_cstart();
	CODE_UNREACHABLE;
}
