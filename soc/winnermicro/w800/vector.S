/*
 * W800 向量表（64 项 × 4B）
 *
 * 布局（rtt 项目 startup_gcc.S 实机验证）：
 *   0      Reset
 *   1-21   CPU 异常（对齐/访问/未定义指令...）→ z_csky_fault
 *   22     TSPEND（任务切换 pending）→ z_csky_tspend
 *   23-31  保留异常 → z_csky_fault
 *   32-63  VIC 外设 IRQ0-31（CORET=IRQ25→向量 57、UART0=IRQ16→向量 48）
 *          → z_csky_irq_common
 *
 * __vectors 常驻 flash（.vectors 段）；启动时 reset.S 拷到 RAM 的
 * irq_vectors（.vdata 段，1024 对齐），VBR 指向 RAM 副本。
 */

#include <zephyr/toolchain.h>

GTEXT(z_csky_reset)
GTEXT(z_csky_fault)
GTEXT(z_csky_tspend)
GTEXT(z_csky_irq_common)

	.section	.vectors, "ax"
	.align	10
	.globl	__vectors
__vectors:
	.long	z_csky_reset		/* 0 */
	.rept	21
	.long	z_csky_fault		/* 1-21 */
	.endr
	.long	z_csky_tspend		/* 22 */
	.rept	9
	.long	z_csky_fault		/* 23-31 */
	.endr
	.rept	32
	.long	z_csky_irq_common	/* 32-63 */
	.endr

	/* RAM 向量表副本（reset.S 拷入；linker 保证 1024 对齐） */
	.section	.vdata, "aw"
	.align	10
	.globl	irq_vectors
irq_vectors:
	.rept	64
	.long	0
	.endr
	.globl	irq_vectors_end
irq_vectors_end:
