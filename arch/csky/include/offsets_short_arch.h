#ifndef ZEPHYR_ARCH_CSKY_INCLUDE_OFFSETS_SHORT_ARCH_H_
#define ZEPHYR_ARCH_CSKY_INCLUDE_OFFSETS_SHORT_ARCH_H_

#include <zephyr/offsets.h>

/* _callee_saved 只有 sp 一个字段：全部现场保存在栈帧上 */
#define _thread_offset_to_sp \
	(___thread_t_callee_saved_OFFSET + ___callee_saved_t_sp_OFFSET)

#define _thread_offset_to_swap_return_value \
	(___thread_t_arch_OFFSET + ___thread_arch_t_swap_return_value_OFFSET)

/* _kernel 偏移 */
#define _kernel_offset_to_current \
	(___kernel_t_cpus_OFFSET + ___cpu_t_current_OFFSET)

#define _kernel_offset_to_irq_stack \
	(___kernel_t_cpus_OFFSET + ___cpu_t_irq_stack_OFFSET)

#define _kernel_offset_to_ready_q_cache \
	(___kernel_t_OFFSET + ___kernel_t_ready_q_OFFSET + \
	 ___ready_q_t_cache_OFFSET)

#endif /* ZEPHYR_ARCH_CSKY_INCLUDE_OFFSETS_SHORT_ARCH_H_ */
