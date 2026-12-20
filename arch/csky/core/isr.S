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
 * 栈策略（2026-12-20 定稿，rtt/FreeRTOS 验证架构）：
 *  - VIC IRQ（向量 32-63）：CHR.ISE=1 硬件切 Int_SP（独立 z_w800_irq_
 *    stack，soc.c），现场帧压 IRQ 栈顶——C 派发从帧底继续向下压（不
 *    踩帧），rte 弹回后 IRQ 栈自清（帧是临时的）。
 *  - CPU 异常域（向量 0-31，含 TSPEND/fault）：不切栈，帧压线程私有栈。
 *  - ISR 抢占切换：不在 IRQ 共享栈上切（被切走线程的帧会被下一个 IRQ
 *    覆盖），改写 TSPEND → rte 回线程 → pending 立即触发 →
 *    z_csky_tspend 在线程私有栈上完成切换。
 *  ⚠️ 2026-12-20 根因教训：曾 ISE=1 + Int_SP 误指 z_interrupt_stacks
 *  （=idle 栈）+ C 派发再软件切栈（sp←栈顶-4）——C 派发压栈直接覆盖
 *  硬件刚压的现场帧 → rte 到垃圾 epc（0x2/0xca/0xc00014d0）开机 1ms
 *  必炸（帧底 0x20003b9c+100=0x20003c00=Int_SP 栈顶，p5/p6 铁证）。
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
 * TSPEND（向量 22，CPU 异常域——不切栈）：线程态切换（arch_swap 触发
 * 或 ISR 抢占经 TSPEND 转发）。CPU 异常域进入不切硬件栈，sp=线程栈，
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
	/* 入口先关中断（rtt tspend_handler 同款）：防止 ISR 执行期间
	 * （C 派发 + 打点耗时可能逼近 1ms tick 周期）被下一个 tick
	 * 嵌套打断——嵌套层会把「线程帧指针」存到 IRQ 栈顶字，覆盖
	 * 第一层的指针，第一层弹回时 rte 到错位帧的 epc = PC 跑飞
	 *（实机 fault 现场 epc=2/0xca/0xc00014d0 每次不同的根源）。
	 * rte 会自动恢复 epsr（进中断前的 IE 状态），无需手工恢复。 */
	psrclr	ee, ie
	SAVE_FULL_FRAME		/* ISE=1 硬件已切 Int_SP，帧压独立 IRQ 栈顶 */

	/* C 派发直接在 IRQ 栈上跑（sp=帧底，向下压不踩帧）。
	 * ⚠️ 旧版这里曾再软件切栈（sp←_kernel.irq_stack-4=栈顶-4），
	 * C 派发压栈直接覆盖硬件刚压的现场帧 = epc=0x2 跑飞根因。 */
	/* a0 = VIC IABR（活动位快照） */
	lrw	r4, 0xE000E300
	ld.w	r0, (r4, 0)
	jbsr	z_csky_enter_irq

	/* 抢占检查：ready_q.cache != current ? */
	lrw	r2, _kernel
	ld.w	r3, (r2, _kernel_offset_to_current)
	ld.w	r5, (r2, _kernel_offset_to_ready_q_cache)
	cmpne	r5, r3
	bf	.Lno_switch

	/* 需要切换：不在 IRQ 共享栈上切（被切走线程的帧会被下一个 IRQ
	 * 覆盖）——写 TSPEND（向量 22=CPU 异常域，不切栈）。rte 回被打断
	 * 线程后（rte 恢复线程态 IE）pending 立即触发，z_csky_tspend 在
	 * 线程私有栈上完成切换（rtt/FreeRTOS 架构同款）。 */
	lrw	r4, 0xE000EC08
	movi	r0, 1
	st.w	r0, (r4, 0)

.Lno_switch:
	RESTORE_FULL_FRAME_AND_RTE

/*
 * CPU 异常（向量 1-21、23-31）：全现场保存后进 fatal（不返回）
 */
SECTION_FUNC(TEXT, z_csky_fault)
	/* fatal 处理全程关中断：实机实证（2026-12-20）fault 链 = 二次
	 * 异常——第一次 fault 的 fatal/LOG 打印很慢，期间 tick 中断再来，
	 * 在炸过的现场上再走 irq_common/rte = PC 飞到 0x2（S 栈扫描帧
	 * lr=08019be8 落在 z_csky_fault 内部 = 异常点在 fault 处理路径
	 * 内）。关中断后 rte 恢复 epsr 也无妨（fatal 不返回）。 */
	psrclr	ee, ie
	/* 重入计数（RAM 0x20007FC0，z_prep_c 每 boot 清零）：同一次 boot
	 * 内第 2 次 fault = 处理链自身在炸（M 风暴实锤：22s 内 27665 圈）
	 * ——完全绕开 UART/LOG/快照链，LED 快闪循环停机。
	 * 判读：LED 持续快闪 = fault 循环；LED 不动 = 单次 fault 正常走
	 * fatal 打印后 Halting（p5/p6 形态）。 */
	lrw	r2, 0x20007FC0
	ld.w	r1, (r2, 0)
	addi	r1, r1, 1
	st.w	r1, (r2, 0)
	movi	r3, 2
	cmphs	r1, r3
	bt	.Lfault_loop_led

	/* 【次优先】任何 jbsr 之前快照 → 固定 RAM 0x20007F80：
	 * +0 epc / +4 异常点 lr / +8 IABR / +12 ISR(int status)。
	 * 2026-12-20 实机教训：打点链（jbsr bt_hex→bt_mark）会毁
	 * r15/r0，之前帧里 lr=08019cxx 全是打点链残留的伪值——
	 * 「谁跳到 0x2」的凶手地址（异常点 lr）必须先落 RAM。
	 * 代价：r0/r1/r2 真值被毁（帧内非真），换 lr/epc 真值。 */
	lrw	r2, 0x20007F80
	mfcr	r0, epc
	st.w	r0, (r2, 0)
	st.w	r15, (r2, 4)
	lrw	r1, 0xE000E300
	ld.w	r1, (r1, 0)
	st.w	r1, (r2, 8)			/* IABR */
	lrw	r1, 0xE000EC00
	ld.w	r1, (r1, 0)
	st.w	r1, (r2, 12)			/* ISR */
	/* 'M' + epc + lr + IABR + ISR + '\n'（快照回放，全部真值） */
	movi	r0, 77				/* 'M' */
	jbsr	z_w800_bt_mark
	lrw	r2, 0x20007F80
	ld.w	r0, (r2, 0)
	jbsr	z_w800_bt_hex
	ld.w	r0, (r2, 4)
	jbsr	z_w800_bt_hex
	ld.w	r0, (r2, 8)
	jbsr	z_w800_bt_hex
	ld.w	r0, (r2, 12)
	jbsr	z_w800_bt_hex
	movi	r0, 10				/* '\n' */
	jbsr	z_w800_bt_mark

	/* fault 次数打点：'N' + 次数 hex（区分第 1/2 次现场） */
	movi	r0, 78				/* 'N' */
	jbsr	z_w800_bt_mark
	mov	r0, r1
	jbsr	z_w800_bt_hex
	movi	r0, 10
	jbsr	z_w800_bt_mark

	/* 原调试打点：SAVE 前的 epc（与 M 行 epc 互证） */
	mfcr	r0, epc
	jbsr	z_w800_bt_hex

	SAVE_FULL_FRAME

	/* 参数顺序（x86/riscv 约定）：r0 = reason, r1 = esf
	 * 注意 K_ERR_CPU_EXCEPTION = 0（fatal_types.h 枚举第一个）——
	 * 之前传 2 被解释成 K_ERR_STACK_CHK_FAIL（"Stack overflow" 误报） */
	movi	r0, 0			/* K_ERR_CPU_EXCEPTION */
	mov	r1, sp			/* esf */
	jbsr	z_csky_fatal_error

/* fault 循环防线：LED 快闪循环停机（z_w800_led_long(5)，240MHz 下
 * 每闪约 0.1s——与单次 fault 的 LED 静止严格可区分） */
.Lfault_loop_led:
	movi	r0, 5
	jbsr	z_w800_led_long
	br	.Lfault_loop_led

.Lfault_hang:
	br	.Lfault_hang
