/*
 * CSKY 架构私有内核函数/宏
 */

#ifndef ZEPHYR_ARCH_CSKY_INCLUDE_KERNEL_ARCH_FUNC_H_
#define ZEPHYR_ARCH_CSKY_INCLUDE_KERNEL_ARCH_FUNC_H_

#include <kernel_arch_data.h>

#ifndef _ASMLANGUAGE

static ALWAYS_INLINE void arch_kernel_init(void)
{
}

static ALWAYS_INLINE void
arch_thread_return_value_set(struct k_thread *thread, unsigned int value)
{
	thread->arch.swap_return_value = value;
}

FUNC_NORETURN void z_csky_fatal_error(unsigned int reason,
				      const struct arch_esf *esf);

static inline bool arch_is_in_isr(void)
{
	return _current_cpu->nested != 0U;
}

#ifdef CONFIG_IRQ_OFFLOAD
void z_irq_do_offload(void);
#endif

#endif /* _ASMLANGUAGE */

#endif /* ZEPHYR_ARCH_CSKY_INCLUDE_KERNEL_ARCH_FUNC_H_ */
