/*
 * 启动期裸打点（boot_trace，rtt 项目同款思路 + RAM 环形缓冲增强）：
 *  - 每个打点同时写入 RAM 环形缓冲（无 UART 依赖，绝不丢）
 *  - 新 boot 第一时刻把上一轮的 RAM 日志 dump 到 UART
 *    （硬复位后 SRAM 保留 → 死机前的完整打点链可回收）
 *  - RAM 区 0x20007F00：在 Zephyr bss（~0x20005C1F 止）之外，安全
 *  - UART 直写保持（早期窗口可用，切换后丢失无妨——RAM 里有底）
 */
#include <stdint.h>

#define BT_RAM_BASE  ((volatile uint32_t *)0x20007F00u)
#define BT_MAGIC     0x4C4F4731u	/* "LOG1" */
#define BT_CAP       60		/* 打点容量（字节） */

/* 索引区：[0]=magic [1]=count，数据区：[2..] 每字节一字（对齐写） */
void z_w800_bt_mark(char c)
{
	volatile uint32_t *ram = BT_RAM_BASE;
	volatile uint32_t *clk_en = (volatile uint32_t *)0x40000E00u;
	volatile uint32_t *fifo   = (volatile uint32_t *)0x4001061Cu;
	volatile uint32_t *tx     = (volatile uint32_t *)0x40010620u;
	uint32_t guard = 2000000u;
	uint32_t cnt;

	/* RAM 环形日志 */
	if (ram[0] != BT_MAGIC) {
		ram[0] = BT_MAGIC;
		ram[1] = 0;
	}
	cnt = ram[1];
	if (cnt < BT_CAP) {
		ram[2 + cnt] = (uint32_t)(uint8_t)c;
		ram[1] = cnt + 1;
	}

	/* UART 直写（尽力而为）。⚠️ 不碰 PSR（不关中断、不恢复）：
	 * 2026-12-20 实机铁证（p21：PSR=0x80000200 缺 IE/EE）——mfcr psr
	 * 读回的 PSR 天生缺位（MM 位已实锤，IE/EE 同样不可靠），用它判
	 * 「调用前 IE 是否开着」再决定 psrset 会漏恢复 → 每次 bt_mark 把
	 * IE/EE 永久关掉 → tick 不再触发、超时全死（k_timer 不 fire、
	 * k_sleep 不返回、shell rx_timer 不起 pollin_calls=0——本轮所有
	 * 「系统静默」现象的总根因之一）。
	 * UART 单字节写本身就是原子的，FIFO 轮询不需要关中断保护。 */
	*clk_en |= (1u << 1);
	while (((*fifo & 0x3Fu) >= 32u) && --guard) {
	}
	*tx = (uint8_t)c;
}

/* 新 boot 早期调用：dump 上一轮 RAM 日志（若存在）后清空 */
void z_w800_bt_dump_prev(void)
{
	volatile uint32_t *ram = BT_RAM_BASE;
	volatile uint32_t *clk_en = (volatile uint32_t *)0x40000E00u;
	volatile uint32_t *fifo   = (volatile uint32_t *)0x4001061Cu;
	volatile uint32_t *tx     = (volatile uint32_t *)0x40010620u;
	uint32_t guard;
	uint32_t cnt, i;

	if (ram[0] != BT_MAGIC || ram[1] == 0) {
		return;			/* 无上轮日志 */
	}
	cnt = ram[1];
	if (cnt > BT_CAP) {
		cnt = BT_CAP;
	}

	*clk_en |= (1u << 1);
	for (i = 0; i < cnt; i++) {
		uint8_t c = (uint8_t)ram[2 + i];
		guard = 2000000u;
		while (((*fifo & 0x3Fu) >= 32u) && --guard) {
		}
		*tx = c;
	}
	/* 分隔 + 清空（本轮开始记） */
	guard = 2000000u;
	while (((*fifo & 0x3Fu) >= 32u) && --guard) {
	}
	*tx = '\r';
	*tx = '\n';
	ram[1] = 0;
}

void z_w800_bt_str(const char *s)
{
	while (*s) {
		z_w800_bt_mark(*s++);
	}
}

/*
 * LED 打点（PB8 快闪 n 次后停机）：无 UART 依赖的死点判定。
 * PB8 低电平点亮（rtt 实机验证的三件套初始化）。
 */
void z_w800_led_mark(int n)
{
	volatile uint32_t *af   = (volatile uint32_t *)0x40011410u;
	volatile uint32_t *dir  = (volatile uint32_t *)0x40011408u;
	volatile uint32_t *den  = (volatile uint32_t *)0x40011404u;
	volatile uint32_t *data = (volatile uint32_t *)0x40011400u;
	const uint32_t bit = 1u << 8;
	int i;
	volatile uint32_t d;

	*af &= ~bit;
	*dir |= bit;
	*den |= bit;
	*data |= bit;			/* 灭 */

	for (i = 0; i < n; i++) {
		*data &= ~bit;		/* 亮 */
		for (d = 0; d < 3000000u; d++) {
		}
		*data |= bit;		/* 灭 */
		for (d = 0; d < 3000000u; d++) {
		}
	}
}

/*
 * 长亮探针：亮 n 次 × 2 秒（与 blink 的 0.25s 短闪完全可区分）。
 * 用于运行态肉眼判读，闪完返回。
 */
void z_w800_led_long(int n)
{
	volatile uint32_t *data = (volatile uint32_t *)0x40011400u;
	const uint32_t bit = 1u << 8;
	int i;
	volatile uint32_t d;

	*data |= bit;			/* 灭 */
	for (i = 0; i < n; i++) {
		*data &= ~bit;		/* 亮 2s */
		for (d = 0; d < 12000000u; d++) {
		}
		*data |= bit;		/* 灭 0.5s */
		for (d = 0; d < 3000000u; d++) {
		}
	}
}

/* 8 位 hex 输出（rtt 'X' 分支同款，fault 现场定位用） */
void z_w800_bt_hex(uint32_t v)
{
	int k;

	for (k = 28; k >= 0; k -= 4) {
		uint32_t nib = (v >> k) & 0xFu;

		/* 去表化：不读 flash rodata（M 风暴实锤 hx[] 读出全 0，
		 * 输出 NUL 而非 '0'）——直接算 ASCII，零内存依赖 */
		z_w800_bt_mark((char)(nib + (nib < 10u ? '0' : ('a' - 10))));
	}
}

uint32_t z_w800_rd32(uint32_t addr)
{
	return *(volatile uint32_t *)addr;
}

/* 调试用：rte 后跳转到此（验证 rte 是否真的跳到了 epc） */
void z_w800_boot_trace(void)
{
	z_w800_bt_mark('B');		/* 'B' = rte 后第一站 */
	while (1) {
	}
}

/* epc 合法性检查：不在代码区 [0x0800f400, 0x08200000) 就报 'B'+epc */
void z_w800_epc_check(uint32_t epc)
{
	if (epc >= 0x0800f400u && epc < 0x08200000u) {
		return;
	}
	z_w800_bt_mark('B');
	z_w800_bt_hex(epc);
}
