/*
 * CSKY 线程态上下文切换 —— 直接切换版（不经 TSPEND 中断）
 *
 * int arch_swap(unsigned int key)
 *   - 调用时中断已锁（key = PSR 快照）
 *   - 保存当前线程现场帧 → current.sp = 帧底
 *   - next = ready_q.cache → current = next → 恢复 next 帧 → rte
 *   - 线程被重新调度（rte 回来）时从 .Lresume 继续
 *
 * 关键：非异常上下文里 mfcr epc 读到的是「上次异常返回地址」（垃圾），
 * 不是当前 PC。所以保存的 epc 必须用 .Lresume 标签地址（lrw 得绝对
 * 地址，链接期常数，== 当前 PC 定位）。
 */
#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>
#include <offsets_short.h>
#include <zephyr/arch/cpu.h>

GTEXT(arch_swap)
GDATA(_kernel)

SECTION_FUNC(TEXT, arch_swap)
	/* 保存当前线程现场（68 字节帧） */
	ipush
	subi	sp, sp, 4
	st.w	r15, (sp)
	subi	sp, sp, 32
	stm	r4-r11, (sp)
	subi	sp, sp, 8
	/* epc = .Lesc 地址（恢复时从这里继续）；epsr = 线程运行态 PSR。
	 *
	 * ⚠️ 2026-12-20 根因（p21 实机铁证，PSR=0x80000200 IE/EE 全 0）：
	 * 不能 mfcr psr——arch_swap 调用时中断已锁（Zephyr 约定 key =
	 * arch_irq_lock()），此时 PSR 的 IE=0；把这个 PSR 存成帧 epsr，
	 * 下次 rte 恢复后 IE 永远关着 → tick 再也不触发（k_timer 不 fire
	 * uptime=0 pollin_calls=0 全部同根因）。必须补回 IE|EE（线程运行
	 * 态 = Z_CSKY_PSR_INIT 0x80000340：S+MM+IE+IC；EE bit7 也要）。 */
	lrw	r0, .Lesc
	mfcr	r1, psr
	/* 帧 epsr 用 MM|EE、**不带 IE**：rte 落到 .Lesc 时线程必须关中断，
	 * 否则「被抢占→TSPEND 把 swap_return_value 又写回 -11」会在
	 * rte 落地与读值之间重演（即 .Lesc 的窗口不止读值那几条）。
	 * .Lesc 读完值后按进入 arch_swap 时的 key 恢复中断态。 */
	lrw	r3, 0x00000300		/* MM(bit9) | EE(bit8)，无 IE */
	or	r1, r3
	st.w	r0, (sp, 0)
	st.w	r1, (sp, 4)

	lrw	r2, _kernel
	ldw	r3, (r2, _kernel_offset_to_current)

	/* current.sp = 帧底；current.swap_return_value = -EAGAIN */
	st.w	sp, (r3, _thread_offset_to_sp)
	lrw	r4, -11
	st.w	r4, (r3, _thread_offset_to_swap_return_value)

	/* next = ready_q.cache */
	ldw	r5, (r2, _kernel_offset_to_ready_q_cache)

	/* current = next */
	st.w	r5, (r2, _kernel_offset_to_current)
	ld.w	sp, (r5, _thread_offset_to_sp)

	/* 恢复 next 现场并 rte */
	ld.w	r0, (sp, 0)
	ld.w	r1, (sp, 4)
	mtcr	r0, epc
	mtcr	r1, epsr
	addi	sp, sp, 8
	ldm	r4-r11, (sp)
	addi	sp, sp, 32
	ld.w	r15, (sp)
	addi	sp, sp, 4
	ipop
	rte

	/* 被重新调度回来（rte 到这里）：r0 = current->swap_return_value
	 *（z_swap 的返回值），然后返回 z_swap 的调用者（r15 已由 RESTORE
	 *  恢复 = z_swap_irqlock 的返回地址）。
	 *
	 * ⚠️ 2026-12-21 根因（实机 shell 随机 "Shell thread error: -11" ：
	 *  k_poll(K_FOREVER) 返回 -EAGAIN，shell 线程退出再没人收串口）：
	 *  rte 恢复的 epsr 是线程态 PSR（IE=1）——.Lesc 这一段在开中断的
	 *  状态下执行。若被 tick 抢占，抢占路径（TSPEND→SAVE_CURRENT_）
	 *  会把本线程的 swap_return_value 改写成 -EAGAIN(-11)；等本线程
	 *  切回来再读该值就读到 -11，而不是 wakeup 时已被置的 0。
	 *  修：先关中断再读值；key（输给 arch_swap 的 irq_lock key）在
	 *  r0 寄存器里被覆盖掉了——不恢复 IE，由调用者（z_swap 契约：
	 *  "返回时中断保持锁定"，调用者计拿锁/解锁）负责 unlock。
	 *  与 ARM z_swap() 同款：先存返回值再 unlock。 */
.Lesc:
	/* 此时中断已关（帧 epsr 不带 IE）。r0 = 进入 arch_swap 时的 key
	 *（RESTORE 恢复的 r0，irq_lock 的 PSR 快照）——先存着。 */
	psrclr	ee, ie
	mov	r2, r0
	lrw	r1, _kernel
	ld.w	r1, (r1, _kernel_offset_to_current)
	ld.w	r0, (r1, _thread_offset_to_swap_return_value)
	/* 按进入时的 key 恢复中断态（arch_irq_unlock 同款：key 实测缺
	 * MM/IE 等位，无条件补 MM|IE|EE = 0x340）。r0 已取到返回值。 */
	lrw	r3, 0x00000340
	or	r2, r3
	mtcr	r2, psr
	rts
