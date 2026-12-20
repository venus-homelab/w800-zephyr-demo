/*
 * CSKY 中断/切换公共汇编（ck804ef）
 *
 * ═══ 68 字节现场帧（从帧底 sp 起，低地址 → 高地址）═══
 *   +0  epc   (cr<4,0>，机器码实测 epc ≡ cr<4,0>)
 *   +4  epsr  (cr<2,0>，被打断时 PSR；硬件在异常进入时自动保存)
 *   +8  r4    +12 r5    +16 r6    +20 r7
 *   +24 r8    +28 r9    +32 r10   +36 r11     (callee-saved)
 *   +40 r15   (lr，jbsr 会毁它，单独保存)
 *   +44 r13   +48 r12   +52 r3    +56 r2   +60 r1   +64 r0
 *        ↑ ipush 区：硬件压栈，低地址 r13 → 高地址 r0；
 *          ipop 从低往高弹、最后恢复 r0（rtt 项目 2026-12-11 实机铁证，
 *          r0 在最高地址槽是线程入口参数正确传递的关键）
 *
 * 保存序（在线程栈上，自顶向下）：ipush → r15 → r4-r11 → epc/epsr
 * 恢复序（自底向上）：            epc/epsr → r4-r11 → r15 → ipop → rte
 *
 * 栈策略：CHR.ISE=0（bootloader 后实测 CHR=0，rtt 项目验证），中断不用
 * 硬件栈切换——现场帧保存在线程自己的栈（无跨线程覆盖风险），C 派发
 * 切到 Zephyr 的 z_interrupt_stacks（软件切换，mips 同款）。
 * r16-r31 不保存：gcc 6.3 -mcpu=ck804ef 实测 16 GPR ABI 不使用（高寄存器
 * 压力函数反汇编验证）；FPU 帧不保存（CONFIG_FPU=n）。
 */

#include <zephyr/toolchain.h>
#include <zephyr/kernel_structs.h>
#include <offsets_short.h>
#include <zephyr/arch/cpu.h>

GTEXT(z_csky_tspend)
GTEXT(z_csky_irq_common)
GTEXT(z_csky_fault)
GTEXT(z_csky_enter_irq)
GTEXT(z_csky_fatal_error)
GTEXT(z_w800_bt_mark)
GTEXT(z_w800_boot_trace)
GTEXT(z_w800_bt_hex)
GTEXT(z_w800_led_mark)
GDATA(_kernel)

/* 保存全现场到线程栈，结束后 sp 指向帧底 */
.macro SAVE_FULL_FRAME
	ipush				/* r13,r12,r3,r2,r1,r0 */
	subi	sp, sp, 4
	st.w	r15, (sp)
	subi	sp, sp, 32
	stm	r4-r11, (sp)
	subi	sp, sp, 8
	mfcr	r0, epc
	mfcr	r1, epsr
	st.w	r0, (sp, 0)
	st.w	r1, (sp, 4)
.endm

/* 从 sp（帧底）恢复全现场并 rte（不返回） */
.macro RESTORE_FULL_FRAME_AND_RTE
	ld.w	r0, (sp, 0)
	ld.w	r1, (sp, 4)
	/* 检查帧的 epc 是否合法（不在代码区打 'B'+epc 报警）。
	 * 保存 r0/r1/r2（C 调用破坏 caller-saved）。 */
	subi	sp, sp, 8
	st.w	r0, (sp, 0)
	st.w	r1, (sp, 4)
	jbsr	z_w800_epc_check
	ld.w	r0, (sp, 0)
	ld.w	r1, (sp, 4)
	addi	sp, sp, 8
	mtcr	r0, epc
	mtcr	r1, epsr
	addi	sp, sp, 8
	ldm	r4-r11, (sp)
	addi	sp, sp, 32
	ld.w	r15, (sp)
	addi	sp, sp, 4
	ipop
	rte
.endm

/* 保存当前线程现场帧指针 + swap_return_value = -EAGAIN
 * 入口：r2 = &_kernel, r3 = current, sp = 帧底
 * 出口：r5 = ready_q.cache（next 线程） */
.macro SAVE_CURRENT_AND_GET_NEXT
	st.w	sp, (r3, _thread_offset_to_sp)
	lrw	r4, -11			/* -EAGAIN */
	st.w	r4, (r3, _thread_offset_to_swap_return_value)
	ld.w	r5, (r2, _kernel_offset_to_ready_q_cache)
.endm

/*
 * TSPEND（VIC IRQ22 → 向量 22）：线程态主动切换（arch_swap 触发）
 * 硬件已把被打断线程的 PSR/PC 存入 EPSR/EPC，帧内 epc/epsr 与硬件
 * 寄存器一致；切换后 rte 顺手恢复 next 线程的断点。
 */
SECTION_FUNC(TEXT, z_csky_tspend)
	/* 先关中断（rtt tspend_handler 第一行 psrclr ee,ie） */
	psrclr	ee, ie

	/* 清 TSPEND pending 状态（0xE000EC0C=0，rtt 的「清状态」同款）——
	 * 不清的话 rte 回去 pending 还在 → 又立刻重入 → 无限 t 循环。 */
	lrw	r1, 0xE000EC0C
	movi	r2, 0
	st.w	r2, (r1, 0)

	SAVE_FULL_FRAME

	lrw	r2, _kernel
	ldw	r3, (r2, _kernel_offset_to_current)

	SAVE_CURRENT_AND_GET_NEXT

	/* current = next */
	st.w	r5, (r2, _kernel_offset_to_current)
	ld.w	sp, (r5, _thread_offset_to_sp)

	RESTORE_FULL_FRAME_AND_RTE

/*
 * 外设 IRQ 公共入口（VIC IRQ0-31 → 向量 32-63 全部指到这里）。
 * 派发后若 ready_q.cache != current 则直接切线程（ISR 内触发抢占的
 * 标准路径，mips 同款）。
 */
SECTION_FUNC(TEXT, z_csky_irq_common)
	SAVE_FULL_FRAME

	/* 切 IRQ 栈：线程帧指针先存 IRQ 栈顶字，C 派发在其下方运行 */
	lrw	r2, _kernel
	ld.w	r3, (r2, _kernel_offset_to_irq_stack)
	st.w	sp, (r3, 0)
	subi	r3, r3, 4
	mov	sp, r3

	/* a0 = VIC IABR（活动位快照） */
	lrw	r4, 0xE000E300
	ld.w	r0, (r4, 0)
	jbsr	z_csky_enter_irq

	/* 弹回线程栈（sp 仍指向 IRQ 栈上存帧指针处） */
	ld.w	sp, (sp, 0)

	/* '1' 弹回线程栈后（打点会改 r0/r15，但帧已保存，无关） */
	movi	r0, 49
	jbsr	z_w800_bt_mark

	/* 抢占检查：ready_q.cache != current ? */
	lrw	r2, _kernel
	ld.w	r3, (r2, _kernel_offset_to_current)
	ld.w	r5, (r2, _kernel_offset_to_ready_q_cache)
	cmpne	r5, r3
	bf	.Lno_switch

	/* '2' 进切换分支 */
	movi	r0, 50
	jbsr	z_w800_bt_mark

	SAVE_CURRENT_AND_GET_NEXT
	st.w	r5, (r2, _kernel_offset_to_current)
	ld.w	sp, (r5, _thread_offset_to_sp)

.Lno_switch:
	RESTORE_FULL_FRAME_AND_RTE

/*
 * CPU 异常（向量 1-21、23-31）：全现场保存后进 fatal（不返回）
 */
SECTION_FUNC(TEXT, z_csky_fault)
	/* 调试：SAVE_FULL_FRAME 之前先读一次 epc 打 hex——看「(SAVE 前)」
	 * 的 epc 是否正常（若 2 则说明异常时 epc 本身就是 2） */
	mfcr	r0, epc
	jbsr	z_w800_bt_hex

	SAVE_FULL_FRAME

	/* 参数顺序（x86/riscv 约定）：r0 = reason, r1 = esf
	 * 注意 K_ERR_CPU_EXCEPTION = 0（fatal_types.h 枚举第一个）——
	 * 之前传 2 被解释成 K_ERR_STACK_CHK_FAIL（"Stack overflow" 误报） */
	movi	r0, 0			/* K_ERR_CPU_EXCEPTION */
	mov	r1, sp			/* esf */
	jbsr	z_csky_fatal_error

.Lfault_hang:
	br	.Lfault_hang
