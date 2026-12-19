/*
 * CSKY 架构线程结构定义（对照 include/zephyr/arch/riscv/thread.h）
 */

#ifndef ZEPHYR_INCLUDE_ARCH_CSKY_THREAD_H_
#define ZEPHYR_INCLUDE_ARCH_CSKY_THREAD_H_

#ifndef _ASMLANGUAGE
#include <zephyr/types.h>

/*
 * 上下文切换只保存栈指针；完整寄存器现场保存在线程栈帧上
 * （68 字节切换帧，见 arch/csky/core/isr.S 的帧布局注释）。
 */
struct _callee_saved {
	unsigned long sp;	/* r14 */
};

typedef struct _callee_saved _callee_saved_t;

struct _thread_arch {
	unsigned int swap_return_value;
};

typedef struct _thread_arch _thread_arch_t;

/* _cpu_arch 用 include/zephyr/arch/structs.h 的 default 空定义 */

#endif /* _ASMLANGUAGE */

#endif /* ZEPHYR_INCLUDE_ARCH_CSKY_THREAD_H_ */
