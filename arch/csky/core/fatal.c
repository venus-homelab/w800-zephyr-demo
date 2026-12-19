/*
 * CSKY 致命错误处理（对照 arch/mips/core/fatal.c）
 */

#include <zephyr/kernel.h>
#include <zephyr/arch/csky/arch.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(os, CONFIG_KERNEL_LOG_LEVEL);

FUNC_NORETURN void z_csky_fatal_error(unsigned int reason,
				      const struct arch_esf *esf)
{
	if (esf != NULL) {
		LOG_ERR(" epc: 0x%08lx", esf->epc);
		LOG_ERR("epsr: 0x%08lx", esf->epsr);
		LOG_ERR("  r0: 0x%08lx  r1: 0x%08lx", esf->r0, esf->r1);
		LOG_ERR("  r2: 0x%08lx  r3: 0x%08lx", esf->r2, esf->r3);
		LOG_ERR("  r4: 0x%08lx  r5: 0x%08lx", esf->r4, esf->r5);
		LOG_ERR("  r6: 0x%08lx  r7: 0x%08lx", esf->r6, esf->r7);
		LOG_ERR(" sp(of frame): %p", (void *)esf);
	}

	z_fatal_error(reason, esf);
	CODE_UNREACHABLE;
}
