/*
 * CSKY (CK804EF) 复位入口
 *
 * 底层参数全部来自 w800-rtt-demo 实机验证（rtt 项目 startup_gcc.S/cpu_init.c）：
 *  - 初始 PSR = 0x80000200（S+MM，中断/异常关）
 *  - 向量表布局：0=Reset、22=TSPEND、32-63=外设 IRQ（VIC）；VBR 指向 RAM 副本
 *  - 向量表必须先于 bss 清零拷到 RAM（.vdata 段），否则清零覆盖
 *  - boot_trace：R=入口、v=向量表拷完、P=进 C 域（z_w800_bt_mark 裸打点）
 */

#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>

GTEXT(z_csky_reset)
GTEXT(z_prep_c)
GTEXT(z_w800_bt_mark)
GTEXT(z_w800_bt_dump_prev)
GTEXT(z_w800_led_mark)
GDATA(__stack)
GDATA(__vectors)
GDATA(irq_vectors)
GDATA(irq_vectors_end)

SECTION_FUNC(TEXT, z_csky_reset)

	/* 关硬件看门狗（0x40011600 ctrl=bit0 enable）：bootloader 引导前开启
	 * 期望 app 喂，Zephyr 不喂 → 超时硬复位 → “自己反复重启”循环；
	 * 且 bootloader 引导失败计数到上限后停止引导（循环有穷尽的根源） */
	lrw	r0, 0x40011608
	movi	r1, 0
	st.w	r1, (r0, 0)

	/* boot_trace：dump 上一轮 RAM 日志（死机前打点回收），再 LED 闪 2 次 */
	jbsr	z_w800_bt_dump_prev

	/* PSR = S + MM，中断/异常关（rtt 实证初始值） */
	lrw	r0, 0x80000200
	mtcr	r0, psr

	/* 启动栈 = SRAM 顶（linker __stack） */
	lrw	r0, __stack
	mov	sp, r0

	/* boot_trace：'R' 复位入口（裸 UART0 打点，无初始化依赖） */
	movi	r0, 82			/* 'R' */
	jbsr	z_w800_bt_mark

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

	/* boot_trace：'v' 向量表拷完 */
	movi	r0, 118			/* 'v' */
	jbsr	z_w800_bt_mark

	/* boot_trace：'P' 即将进 C 域 */
	movi	r0, 80			/* 'P' */
	jbsr	z_w800_bt_mark

	jbsr	z_prep_c

	/* z_prep_c 不返回 */
.Lreset_hang:
	br	.Lreset_hang
