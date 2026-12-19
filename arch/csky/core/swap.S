/*
 * CSKY 线程态上下文切换（TSPEND 机制，rtt 项目 context_x804.S 实机验证）
 *
 * int arch_swap(unsigned int key)
 *   - 调用时中断已锁（key = arch_irq_lock() 的 PSR 快照）
 *   - 置位 VIC TSPEND pending → psrset 开中断 → TSPEND(IRQ22, 最低优先级)
 *     立即进入 z_csky_tspend 完成切换
 *   - 线程被重新调度后 rte 回到 psrset 之后（EPSR/EPC 恢复），
 *     r0 = 现场恢复的 key → mtcr 恢复中断状态（Zephyr 语义：
 *     arch_swap 返回时调用者视为已解锁）→ 返回 swap_return_value
 */

#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>
#include <offsets_short.h>
#include <zephyr/arch/cpu.h>

GTEXT(arch_swap)
GDATA(_kernel)

SECTION_FUNC(TEXT, arch_swap)
	/* 触发 TSPEND（pending set：0xE000EC08 写 bit0，IE 关时先挂起） */
	lrw	r1, 0xE000EC08
	movi	r2, 1
	st.w	r2, (r1, 0)

	/* 开中断：TSPEND 立即抢占，线程在此切出 */
	psrset	ee, ie

	/* ——重新调度回来，从这继续（rte: PC=EPC、PSR=EPSR，IE=1）—— */

	/* 恢复调用者的中断状态（key 含原 IE/EE） */
	mtcr	r0, psr

	/* 返回值 = 当前线程 swap_return_value */
	lrw	r1, _kernel
	ld.w	r1, (r1, _kernel_offset_to_current)
	ld.w	r0, (r1, _thread_offset_to_swap_return_value)
	rts
