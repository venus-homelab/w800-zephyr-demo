/*
 * CSKY 架构公共头（对照 include/zephyr/arch/mips/arch.h）
 */

#ifndef ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_H_
#define ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_H_

#include <zephyr/arch/csky/thread.h>
#include <zephyr/arch/csky/exception.h>
#include <zephyr/arch/common/sys_bitops.h>
#include <zephyr/arch/common/sys_io.h>
#include <zephyr/arch/common/ffs.h>

#include <zephyr/irq.h>
#include <zephyr/sw_isr_table.h>
#include <zephyr/devicetree.h>

/* ck804ef ABI：sp 8 字节对齐（rtt 项目 rt_hw_stack_init 同款） */
#define ARCH_STACK_PTR_ALIGN 8

#define OP_LOADREG ldw
#define OP_STOREREG stw

/* PSR 位（ck804ef，以 SDK core_804.h 的 PSR_Type 为准，2026-12-20 修正）：
 *   bit6  IE   Interrupt effective（中断使能）
 *   bit7  IC   Interrupt control（中断控制）
 *   bit8  EE   Abnormal effective（异常使能）
 *   bit9  MM   Unsymmetrical masking
 *   bit31 S    Superuser
 * ⚠️ 之前把 IE/EE/IC 写错了一位（IE=bit8/EE=bit7/IC=bit6）——按 SDK 修正。
 * 0x80000340 = S|MM|EE|IE（SDK 视角：bit9+bit8+bit6）正好是线程态答案。 */
#define Z_CSKY_PSR_S   (1u << 31)	/* 特权模式 */
#define Z_CSKY_PSR_MM  (1u << 9)
#define Z_CSKY_PSR_EE  (1u << 8)	/* 异常使能 */
#define Z_CSKY_PSR_IC  (1u << 7)	/* 中断控制 */
#define Z_CSKY_PSR_IE  (1u << 6)	/* 中断使能 */

/* 线程初始 PSR：S(bit31) + MM(bit9) + EE(bit8) + IE(bit6)。
 * 0x140（无 MM）在 W800 实测锁死（rtt 项目 2026-12-09 结论），
 * 0x80000340 为 FreeRTOS 对齐值，rtt 项目实机长期验证。 */
#define Z_CSKY_PSR_INIT 0x80000340u

/* VIC（ck804 中断控制器）寄存器——按 SDK core_804.h 的 VIC_Type 布局
 * （VIC_BASE = TCIP_BASE + 0x100 = 0xE000E100）：
 *   ISER[0] @ +0x000 (0xE000E100)  set enable（IRQ 0-31）
 *   ISER[1] @ +0x004 (0xE000E104)  set enable（IRQ 32-63）
 *   ICER[0] @ +0x080 (0xE000E180)  clear enable
 *   ISPR[0] @ +0x100 (0xE000E200)  set pend
 *   ICPR[0] @ +0x180 (0xE000E280)  clear pend
 *   IABR[0] @ +0x200 (0xE000E300)  active status
 *   ISR     @ +0xB00 (0xE000EC00)  interrupt status
 *   TSPEND  @ +0xB08 (0xE000EC08)  task pending
 *   TSABR   @ +0xB0C (0xE000EC0C)  tspend acknowledge
 *   TSPR    @ +0xB10 (0xE000EC10)  tspend priority
 * 注意：之前把 ICER 写成了 0xE000E104（实际是 ISER[1]，使能 32-63 号中断）、
 * ICPR 写成 0xE000E180（实际是 ICER[0]，清使能）——全部错位，已修正。 */
#define Z_CSKY_VIC_ISER     (*(volatile uint32_t *)0xE000E100u)
#define Z_CSKY_VIC_ICER     (*(volatile uint32_t *)0xE000E180u)
#define Z_CSKY_VIC_ISPR_GEN (*(volatile uint32_t *)0xE000E200u)
#define Z_CSKY_VIC_ICPR     (*(volatile uint32_t *)0xE000E280u)
#define Z_CSKY_VIC_IABR     (*(volatile uint32_t *)0xE000E300u)
#define Z_CSKY_VIC_TSPEND_SET   (*(volatile uint32_t *)0xE000EC08u)
#define Z_CSKY_VIC_TSPEND_CLR   (*(volatile uint32_t *)0xE000EC0Cu)
#define Z_CSKY_VIC_TSPR     (*(volatile uint32_t *)0xE000EC10u)
#define Z_CSKY_IRQ_TSPEND   22

#ifndef _ASMLANGUAGE
#include <zephyr/sys/util.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STACK_ROUND_UP(x) ROUND_UP(x, ARCH_STACK_PTR_ALIGN)

void arch_irq_enable(unsigned int irq);
void arch_irq_disable(unsigned int irq);
int arch_irq_is_enabled(unsigned int irq);
void z_irq_spurious(const void *unused);

#define ARCH_IRQ_CONNECT(irq_p, priority_p, isr_p, isr_param_p, flags_p) \
	{								 \
		Z_ISR_DECLARE(irq_p, 0, isr_p, isr_param_p);		 \
	}

static ALWAYS_INLINE unsigned int arch_irq_lock(void)
{
	unsigned int key;

	__asm__ volatile("mfcr %0, psr" : "=r"(key));
	__asm__ volatile("psrclr ee, ie");
	/* 返回整份 PSR 快照（FreeRTOS SaveLocalPSR 同款语义）——不要只取
	 * IE/EE 位：mfcr psr 读回的位不可靠（MM 位已实锤缺，IE 位同样
	 * 可能读回 0），key 里若 IE 被读成 0，unlock 就不再恢复 IE →
	 * 一次 irq_lock/unlock 配对就把 IE 永久关掉（实机 2026-12-20
	 * p21/p24：PSR=0x80000200 IE/EE 全 0、tick 死、k_timer/k_sleep/
	 * shell rx_timer 全停）。 */
	return key;
}

static ALWAYS_INLINE void arch_irq_unlock(unsigned int key)
{
	/* FreeRTOS RestoreLocalPSR 同款：整写 PSR（mtcr psr）。
	 * ⚠️ 无条件补 MM + IE + EE 位：mfcr psr 读回的位不可靠（实测缺
	 * MM；idle 里 mfcr 读回缺 IE/EE → 写回后 idle 的 PSR=0x80000200
	 * IE/EE=0 → idle 期间 tick 永不响应，p30 铁证）。无条件补 IE/EE
	 * 在单核 Zephyr 的 irq_lock 语义下等价于「恢复可中断态」。 */
	key |= Z_CSKY_PSR_MM | Z_CSKY_PSR_IE | Z_CSKY_PSR_EE;
	__asm__ volatile("mtcr %0, psr" : : "r"(key));
}

static ALWAYS_INLINE bool arch_irq_unlocked(unsigned int key)
{
	return (key & Z_CSKY_PSR_IE) != 0U;
}

static ALWAYS_INLINE void arch_nop(void)
{
	__asm__ volatile("nop");
}

extern uint32_t sys_clock_cycle_get_32(void);

static inline uint32_t arch_k_cycle_get_32(void)
{
	return sys_clock_cycle_get_32();
}

extern uint64_t sys_clock_cycle_get_64(void);

static inline uint64_t arch_k_cycle_get_64(void)
{
	return sys_clock_cycle_get_64();
}

#ifdef __cplusplus
}
#endif

#endif /* _ASMLANGUAGE */

#endif /* ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_H_ */
