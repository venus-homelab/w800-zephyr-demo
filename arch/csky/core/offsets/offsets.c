/*
 * 生成汇编用偏移常量
 */

#include <kernel_arch_data.h>
#include <gen_offset.h>
#include <kernel_offsets.h>

GEN_OFFSET_SYM(_thread_arch_t, swap_return_value);

GEN_OFFSET_SYM(_callee_saved_t, sp);

GEN_OFFSET_SYM(_kernel_t, ready_q);
GEN_OFFSET_SYM(_ready_q_t, cache);
GEN_OFFSET_SYM(_cpu_t, current);
GEN_OFFSET_SYM(_cpu_t, nested);
GEN_OFFSET_SYM(_cpu_t, irq_stack);

GEN_ABSOLUTE_SYM(__struct_arch_esf_SIZEOF,
		 STACK_ROUND_UP(sizeof(struct arch_esf)));

GEN_ABS_SYM_END
