/*
 * CSKY 新线程初始化：构造与切换汇编同构的 68 字节现场帧
 * （布局铁证见 arch/csky/core/isr.S 头注释）
 */

#include <zephyr/kernel.h>

extern void z_thread_entry(k_thread_entry_t thread, void *arg1, void *arg2,
			   void *arg3);
extern void z_w800_led_mark(int n);

void arch_new_thread(struct k_thread *thread, k_thread_stack_t *stack,
		     char *stack_ptr, k_thread_entry_t entry, void *p1,
		     void *p2, void *p3)
{
	struct arch_esf *frame;

	/* 帧顶对齐到 ipush 区结束位置（68 字节帧底 = stack_ptr - 68） */
	frame = Z_STACK_PTR_ALIGN(
		Z_STACK_PTR_TO_FRAME(struct arch_esf, stack_ptr));

	frame->epc = (unsigned long)z_thread_entry;
	frame->epsr = Z_CSKY_PSR_INIT;

	frame->r4 = 0;
	frame->r5 = 0;
	frame->r6 = 0;
	frame->r7 = 0;
	frame->r8 = 0;
	frame->r9 = 0;
	frame->r10 = 0;
	frame->r11 = 0;
	frame->r15 = 0;		/* lr：无返回（线程函数不返回） */

	/* ipush 区：低地址 r13 → 高地址 r0，ipop 最后恢复 r0（入口参数） */
	frame->r13 = 0;
	frame->r12 = 0;
	frame->r3 = (unsigned long)p3;
	frame->r2 = (unsigned long)p2;
	frame->r1 = (unsigned long)p1;
	frame->r0 = (unsigned long)entry;

	thread->callee_saved.sp = (unsigned long)frame;
}
