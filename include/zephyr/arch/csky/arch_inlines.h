/*
 * CSKY 架构 inline（对照 include/zephyr/arch/mips/arch_inlines.h）
 */

#ifndef ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_INLINES_H
#define ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_INLINES_H

#include <zephyr/kernel_structs.h>

static ALWAYS_INLINE unsigned int arch_num_cpus(void)
{
	return CONFIG_MP_MAX_NUM_CPUS;
}

#endif /* ZEPHYR_INCLUDE_ARCH_CSKY_ARCH_INLINES_H */
