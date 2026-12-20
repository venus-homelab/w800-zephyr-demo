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
		/* 栈回溯：从 esf（帧底）向高地址扫 32 个字，打印「像代码
		 * 地址（0x0800xxxx）」的值（返回地址）——帮助找 fault 来源 */
		extern void z_w800_bt_mark(char c);
		extern void z_w800_bt_hex(unsigned int v);
		const uint32_t *sp = (const uint32_t *)esf;

		z_w800_bt_mark('\r');
		z_w800_bt_mark('\n');
		z_w800_bt_mark('S');	/* 栈扫描 */
		for (int i = 0; i < 32; i++) {
			uint32_t v = sp[i];

			z_w800_bt_mark(' ');
			z_w800_bt_hex(v);
		}
	}
	if (esf != NULL) {
		/* 串口直出 fault 现场（LOG 未初始化时 LOG_ERR 是空操作）：
		 * 'F' + epc 8hex + '/' + epsr 8hex，rtt 'X' 分支同款 */
		extern void z_w800_bt_mark(char c);
		extern void z_w800_bt_hex(unsigned int v);
		z_w800_bt_mark('\r');
		z_w800_bt_mark('\n');
		z_w800_bt_mark('F');
		z_w800_bt_hex(esf->epc);
		z_w800_bt_mark('/');
		z_w800_bt_hex(esf->epsr);
		z_w800_bt_mark('/');
		z_w800_bt_hex((unsigned int)esf->r0);
		z_w800_bt_mark('/');
		z_w800_bt_hex((unsigned int)esf->r15);
		z_w800_bt_mark('/');
		z_w800_bt_hex((unsigned int)esf->r4);
		z_w800_bt_mark('/');
		z_w800_bt_hex((unsigned int)esf->r13);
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
