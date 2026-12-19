/*
 * CSKY 异常/中断现场帧（68 字节，tspend 与 IRQ 共用，见 isr.S 布局注释）
 */

#ifndef ZEPHYR_INCLUDE_ARCH_CSKY_EXCEPTION_H_
#define ZEPHYR_INCLUDE_ARCH_CSKY_EXCEPTION_H_

#ifndef _ASMLANGUAGE
#include <zephyr/types.h>
#include <zephyr/toolchain.h>

struct arch_esf {
	unsigned long epc;	/* cr<4,0>：返回地址（机器码实测 =cr<4,0>） */
	unsigned long epsr;	/* cr<2,0>：被打断时 PSR */
	unsigned long r4;
	unsigned long r5;
	unsigned long r6;
	unsigned long r7;
	unsigned long r8;
	unsigned long r9;
	unsigned long r10;
	unsigned long r11;
	unsigned long r15;	/* lr */
	/* 以下 6 个为 ipush 区（硬件压栈：低地址 r13 → 高地址 r0，
	 * ipop 从低往高弹最后恢复 r0——rtt 项目 2026-12-11 实机铁证） */
	unsigned long r13;
	unsigned long r12;
	unsigned long r3;
	unsigned long r2;
	unsigned long r1;
	unsigned long r0;
};

#ifdef __cplusplus
}
#endif

#endif /* _ASMLANGUAGE */

#endif /* ZEPHYR_INCLUDE_ARCH_CSKY_EXCEPTION_H_ */
