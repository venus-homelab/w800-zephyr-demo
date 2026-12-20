/*
 * W800 SoC 初始化（z_prep_c 调用，bss/data 就位后、z_cstart 前）
 * 序列照抄 rtt 项目 cpu_init.c 实机验证值。
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <kernel_internal.h>
#include <soc.h>

/*
 * 独立 IRQ 栈（软件切栈用，ISE=0 姿势）。
 *
 * 根因（2026-12-20 实机铁证，p5/p6 两轮复现）：之前 Int_SP 与
 * _kernel.cpus[0].irq_stack 都指向 z_interrupt_stacks+4096——而
 * z_interrupt_stacks[0] 就是 idle 线程的栈（HWMv2：K_KERNEL_PINNED_
 * STACK_ARRAY_DEFINE，kernel/init.c:509 赋 irq_stack）。ISE=1 时 tick
 * 现场帧被硬件压在 Int_SP 区（=idle 栈顶部，实机帧底 0x20003b9c+100
 * = 0x20003c00 = 栈顶），C 派发（announce 链）从栈顶-4 向下压栈直接
 * 覆盖现场帧 → epc 槽变栈上垃圾 → rte 起飞（epc=0x2/0xca/0xc00014d0），
 * 固定炸在开机第一个 tick（idle 初始帧就在栈顶正下方）。
 *
 * 修复：ISE=0（异常帧压被打断线程自己的栈，私有）+ C 派发软件切到
 * 本独立栈（Zephyr mips 同款）。数组多开 16B，让 isr.S 的
 * `st.w sp,(r3,0)`（帧指针存顶字）落在数组内不越界。
 */
static uint8_t z_w800_irq_stack[CONFIG_ISR_STACK_SIZE + 16] __aligned(16);

static int z_w800_irq_stack_init(void)
{
	/* 必须赶在 coret 开中断（PRE_KERNEL_2 sys_clock_driver_init）
	 * 之前覆盖 kernel/init.c:509 的默认值（z_interrupt_stacks 顶） */
	_kernel.cpus[0].irq_stack =
		(char *)(z_w800_irq_stack + CONFIG_ISR_STACK_SIZE);
	return 0;
}
SYS_INIT(z_w800_irq_stack_init, PRE_KERNEL_1, 0);

/* vector.S：RAM 向量表副本 */
extern uint32_t irq_vectors[];
extern uint32_t __vectors[];

/* 从 flash 向量表拷到 RAM 副本（256 字节 = 64 项 × 4）。
 * 注意：必须在 z_data_copy 之后调用（否则会被 data copy 覆盖，
 * 见 prep_c.c 注释）。 */
void z_w800_vectors_copy(void)
{
	uint32_t i;

	for (i = 0; i < 64u; i++) {
		irq_vectors[i] = __vectors[i];
	}
}

void z_w800_cpu_core_init(void)
{
	/* VBR → RAM 向量表副本（XIP flash 向量表读延迟大，rtt 结论） */
	__asm__ volatile("mtcr %0, vbr" : : "r"(irq_vectors));

	/* CHR 按 rtt 官方 cpu_init.c 顺序：先 Int_SP，后 ISE+IAE。
	 *  Int_SP（cr<15,1>）= 独立 IRQ 栈顶（z_w800_irq_stack）——⚠️ 不能
	 *  是 z_interrupt_stacks：那块就是 idle 线程栈（HWMv2），ISE=1 时
	 *  硬件把 IRQ 现场帧压在 Int_SP 栈顶，与 idle 栈重叠 = epc=0x2
	 *  跑飞根因（p5/p6 帧底 0x20003b9c+100=0x20003c00=Int_SP 栈顶铁证）。
	 *  ISE bit14：VIC IRQ（向量 32-63）进入时硬件切 Int_SP 栈——实测
	 *  必开（ISE=0 时 p7/p8 异常态 flash 数据读出 0/挂死，M 风暴）。
	 *  IAE bit4：全局中断允许（不开则 tick/TSPEND 全不响）。
	 *  CPU 异常域（向量 0-31，含 TSPEND/fault）不切栈——帧压线程私有
	 *  栈（rtt trap 同款），所以 ISR 抢占切换走 TSPEND（isr.S）。 */
	__asm__ volatile("mtcr %0, cr<15, 1>" : :
			 "r"((uint32_t)(z_w800_irq_stack +
					CONFIG_ISR_STACK_SIZE)));
	{
		uint32_t chr;

		__asm__ volatile("mfcr %0, cr<31, 0>" : "=r"(chr));
		Z_CSKY_VIC_TSPR = 0xFFu;
		chr |= (1u << 14) | (1u << 4);	/* ISE | IAE */
		__asm__ volatile("mtcr %0, cr<31, 0>" : : "r"(chr));
	}

	/* VIC：清 active 与 pending（官方：IABR[0]=0、ICPR[0]=0xFFFFFFFF），
	 * 另清 bootloader 遗留的 IRQ 使能位（ISER=a20003fe）。 */
	Z_CSKY_VIC_ICER = 0xFFFFFFFFu;
	Z_CSKY_VIC_IABR = 0u;
	Z_CSKY_VIC_ICPR = 0xFFFFFFFFu;

	/* VIC：清 bootloader 遗留的外设 IRQ 使能与 pending（ISER=a20003fe
	 * 是 bootloader 留下的——IE 一开残留 IRQ 立即触发，派发到未连接的
	 * spurious 会直接 fatal）。rtt 用空壳 IRQ_Handler 容忍了它们，
	 * Zephyr 走官方派发必须干净启动。TSPEND 是核心异常不受影响。 */
	Z_CSKY_VIC_ICER = 0xFFFFFFFFu;
	Z_CSKY_VIC_ICPR = 0xFFFFFFFFu;

	/* TSPEND 状态清零 */
	Z_CSKY_VIC_TSPEND_CLR = 0u;

	{
		extern void z_w800_bt_mark(char c);
		z_w800_bt_mark('I');
	}
}
