/*
 * CSKY (CK804EF) 复位入口
 *
 * 底层参数全部来自 w800-rtt-demo 实机验证（rtt 项目 startup_gcc.S/cpu_init.c）：
 *  - 初始 PSR = 0x80000200（S+MM，中断/异常关）
 *  - 向量表布局：0=Reset、22=TSPEND、32-63=外设 IRQ（VIC）；VBR 指向 RAM 副本
 *  - 向量表必须先于 bss 清零拷到 RAM（.vdata 段），否则清零覆盖
 */

#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>

GTEXT(z_csky_reset)
GTEXT(z_prep_c)
GDATA(__stack)
GDATA(__vectors)
GDATA(irq_vectors)
GDATA(irq_vectors_end)

SECTION_FUNC(TEXT, z_csky_reset)
	/* PSR = S + MM，中断/异常关（rtt 实证初始值） */
	lrw	r0, 0x80000200
	mtcr	r0, psr

	/* 启动栈 = SRAM 顶（linker __stack） */
	lrw	r0, __stack
	mov	sp, r0

	/* 向量表 flash(__vectors) → RAM(irq_vectors)，256 字节（64 项 × 4）。
	 * 必须在 z_prep_c 的 bss 清零之前完成（.vdata 不算 bss，但保险起见
	 * 沿用 rtt 顺序：先拷贝再进 C 域）。 */
	lrw	r1, __vectors
	lrw	r2, irq_vectors
	lrw	r3, irq_vectors_end
	subu	r3, r2
.Lvec_copy:
	ld.w	r0, (r1, 0)
	st.w	r0, (r2, 0)
	addi	r1, 4
	addi	r2, 4
	subi	r3, 4
	cmpnei	r3, 0
	bt	.Lvec_copy

	jbsr	z_prep_c

	/* z_prep_c 不返回 */
.Lreset_hang:
	br	.Lreset_hang
