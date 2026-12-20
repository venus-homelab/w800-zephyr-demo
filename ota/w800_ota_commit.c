/*
 * W800 OTA —— 触发自搬 + 复位（commit）
 *
 * 两条路径：
 *  1) 自搬更新器（.ramfunc 段 → 链接到 RAM，XIP 擦写期间 CPU 不取指）：
 *     把 app_ota 区里的 OTA 镜像按「头 64B → app 区 0xf000，payload →
 *     0xf400」搬进 app 区，然后写 reboot reason=RUN（0）→ ？——不，
 *     是 bootloader 在 OTA 完成（wm_ota_ops_reboot 写 reason=5）后解的。
 *     这里走「不经过 bootloader」的路径：自搬后直接复位，bootloader 正常
 *     启动 app（app 头已是有效的新镜像）。
 *
 *  2) 触发路径的选择：本实现做 2（自搬）。原因：串口 OTA 场景下设备
 *     没有 WiFi/网络，SDK bootloader 的「app_ota 更新」判定来自 update flag
 *     （reboot reason / 寄存器），不保证在我们路径下被置位。自搬是完全
 *     确定的，且 rtt 项目实机验证过。
 *
 * 自搬约束（rtt wm_flash_min.c 的血泪教训）：
 *   - 自搬代码与它调用的 flash 操作全部必须在 RAM 执行（.ramfunc 段，
 *     启动时由 linker 给的 __ramfunc_load_start 拷贝到 RAM）；
 *   - 不能调用任何 flash 里的函数/常量（否则 XIP 擦写中取指 = 死）；
 *   - 擦写用同一套寄存器序列（WREN 0x06 / PP 0x02 / SE 0x20）；
 *   - 完成后 WDT 复位（WDT 0x40011600，写 load=0x100、ctrl=3）。
 */

#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>
#include "w800_ota.h"

#define FLC_BASE   0x40002000u
#define FLC_CMD    (*(volatile uint32_t *)(FLC_BASE + 0x00u))
#define FLC_START  (*(volatile uint32_t *)(FLC_BASE + 0x04u))
#define FLC_ADDR   (*(volatile uint32_t *)(FLC_BASE + 0x10u))
#define FL_FIFO(i) (*(volatile uint32_t *)(0x40000000u + (uint32_t)(i) * 4u))

#define FLC_START_BIT BIT(8)
#define CI_CMD(c)    ((uint32_t)(c) & 0xFFu)
#define CI_SE        BIT(11)
#define CI_PP        BIT(12)
#define CI_HASDATA   BIT(15)
#define CI_DATASZ(n) ((((uint32_t)(n)) & 0x3FFu) << 16)
#define CI_HASADDR   BIT(31)
#define FLC_ADDR_MASK 0x1FFFFFFu
#define FL_PAGE       256u
#define FL_SECTOR     4096u

#define WDT_BASE   0x40011600u
#define WDT_LOAD   (*(volatile uint32_t *)(WDT_BASE + 0x00u))
#define WDT_CTRL   (*(volatile uint32_t *)(WDT_BASE + 0x08u))
#define WDT_INTCLR (*(volatile uint32_t *)(WDT_BASE + 0x0Cu))

#define APP_HEADER_OFF  0x0000f000u
#define APP_RUN_OFF     0x0000f400u

extern char __ramfunc_start[];
extern char __ramfunc_end[];
extern char __ramfunc_load_start[];

static uint8_t sbuf[FL_PAGE];	/* .bss，RAM 常驻 */

/* ---- 自搬阶段用的 RAM 内联 flash 原语（全部 __ramfunc，禁止外部调用） ---- */
__ramfunc static void rc_exec(void)
{
	FLC_START = (FLC_START & 0xFFu) | FLC_START_BIT;
	while (FLC_START & FLC_START_BIT) {
	}
}

__ramfunc static void rc_wren(void)
{
	FLC_CMD = CI_CMD(0x06);
	rc_exec();
}

__ramfunc static void rc_page(uint32_t addr, const uint8_t *buf, uint32_t len)
{
	uint32_t words = (len + 3u) / 4u;
	uint32_t i, j;

	for (i = 0; i < words; i++) {
		uint32_t v = 0;

		for (j = 0; j < 4u; j++) {
			if (i * 4u + j < len) {
				v |= (uint32_t)buf[i * 4u + j] << (8u * j);
			}
		}
		FL_FIFO(i) = v;
	}
	rc_wren();
	FLC_CMD = CI_CMD(0x02) | CI_PP | CI_HASDATA | CI_DATASZ(len - 1u) | CI_HASADDR;
	FLC_ADDR = addr & FLC_ADDR_MASK;
	rc_exec();
}

__ramfunc static void rc_erase(uint32_t addr)
{
	rc_wren();
	FLC_CMD = CI_CMD(0x20) | CI_SE | CI_HASADDR;
	FLC_ADDR = addr & FLC_ADDR_MASK;
	rc_exec();
}

/* 自搬：把 app_ota 的 OTA img 搬进 app 区（0xf000 头 + 0xf400 起 payload） */
__ramfunc static void rc_selfcopy(uint32_t total)
{
	uint32_t pa;
	uint32_t payload_len;
	uint32_t off;

	if (total < W800_OTA_HEADER_LEN) {
		return;
	}
	payload_len = total - W800_OTA_HEADER_LEN;

	/* 1) 头 64B → app_ota 头 → app 区 0xf000 */
	for (off = 0; off < W800_OTA_HEADER_LEN; off += FL_PAGE) {
		uint32_t n = W800_OTA_HEADER_LEN - off;
		uint32_t i;

		for (i = 0; i < n; i++) {
			sbuf[i] = *(const volatile uint8_t *)(0x08000000u +
							      W800_OTA_PART_OFF + off + i);
		}
		if (APP_HEADER_OFF + off < FL_SECTOR) {
			rc_erase(APP_HEADER_OFF + off);
		}
		rc_page(APP_HEADER_OFF + off, sbuf, n);
	}
	/* 2) payload → 0xf400 起 */
	for (pa = APP_RUN_OFF; pa < APP_RUN_OFF + payload_len; pa += FL_PAGE) {
		uint32_t i;
		uint32_t n = FL_PAGE;

		if (pa + n > APP_RUN_OFF + payload_len) {
			n = (APP_RUN_OFF + payload_len) - pa;
		}
		if ((pa % FL_SECTOR) == 0) {
			rc_erase(pa);
		}
		for (i = 0; i < n; i++) {
			sbuf[i] = *(const volatile uint8_t *)(0x08000000u +
							      W800_OTA_PART_OFF +
							      W800_OTA_HEADER_LEN +
							      (pa - APP_RUN_OFF) + i);
		}
		rc_page(pa, sbuf, n);
	}
}

/* 从 RAM 里执行自搬（fork 技巧：先拷 .ramfunc 到 RAM，再跳入） */
int w800_ota_trigger(void)
{
	uint32_t naddr;
	uint32_t rsz = (uint32_t)(__ramfunc_end - __ramfunc_start);

	if (rsz == 0) {
		return -ENOTSUP;
	}
	/* 停 tick（擦写期间 ISR 取指 = 死，rtt 实证） */
	*(volatile uint32_t *)0xE000E010u = 0u;
	/* 拷 ramfunc 到 RAM */
	memcpy(__ramfunc_start, __ramfunc_load_start, rsz);
	/* 触发自搬（头 + payload） */
	{
		uint32_t total;

		/* 从 app_ota 头部读 img_len */
		total = *(const volatile uint32_t *)(0x08000000u +
						     W800_OTA_PART_OFF + 12u) +
			W800_OTA_HEADER_LEN;
		if (total < W800_OTA_HEADER_LEN ||
		    total > W800_OTA_PART_SIZE) {
			return -EINVAL;
		}
		rc_selfcopy(total);
	}
	/* 复位：WDT 立即超时 */
	WDT_CTRL = 0u;
	WDT_INTCLR = 1u;
	WDT_LOAD = 0x100u;
	WDT_CTRL = 0x3u;
	while (1) {
	}
	(void)naddr;
	return 0;
}
