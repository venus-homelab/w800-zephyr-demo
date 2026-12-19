/*
 * C 域初始化（对照 arch/mips/core/prep_c.c）：
 * bss/data 就位后、z_cstart 前，完成 csky 核心部件使能。
 */

#include <kernel_internal.h>
#include <zephyr/irq.h>
#include <zephyr/arch/csky/arch.h>

extern void z_w800_cpu_core_init(void);

void z_prep_c(void)
{
	z_bss_zero();
	z_data_copy();

	/* SoC 层：VBR=RAM 向量表、IRQ 栈指针、CHR、VIC TSPR（rtt 验证序列） */
	z_w800_cpu_core_init();

	z_cstart();
	CODE_UNREACHABLE;
}
